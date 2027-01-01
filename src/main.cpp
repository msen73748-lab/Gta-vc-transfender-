// VCTranfender 0.6 - choose your car colours at Pay 'n' Spray.
// GTA: Vice City Android 1.09, 32-bit (armeabi-v7a) only.
#include <mod/amlmod.h>
#include <dlfcn.h>
#include <time.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdint.h>
#include <string.h>

// Redirects single "BL" instructions inside the game, instead of hooking whole functions.
// Other mods (CLEO etc.) hook function entries; this leaves every entry untouched.

#include "callsite.h"

MYMOD(net.vctranfender, VCTranfender, 0.6, You)

#define LOGFILE "/storage/emulated/0/Android_unprotected/data/com.rockstargames.gtavc/mods/vctranfender_log.txt"
static void logf_(const char* fmt, ...) {
    static int lines = 0;
    if (lines >= 200) return;
    FILE* f = fopen(LOGFILE, lines++ ? "a" : "w");
    if (!f) return;
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f); fclose(f);
}

#ifdef __arm__
struct Vec { float x, y, z; };
struct Rect { float x1, y1, x2, y2; };
struct Rgba { unsigned char r, g, b, a; };

static void*       (*FindVehicle)();
static bool        (*InsideGarage)(void*, Vec);
static float       (*GroundZ)(float, float, float, bool*);
static void        (*PlaceMarker)(unsigned, unsigned short, Vec&, float, unsigned char, unsigned char,
                                  unsigned char, unsigned char, unsigned short, float, short);
#include <math.h>
static void        (*DrawRect)(const Rect&, const Rgba&);
static const Rgba* colours;          // CVehicleModelInfo::ms_vehicleColourTable
static int         (*ScreenW)();
static int         (*ScreenH)();
static int         (*FingerPos)(int, int*, int*, float*);
static int         (*FingerState)(int, int);

template <class T> static T& field(void* o, int off) { return *(T*)((char*)o + off); }
// Offsets checked against libGTAVC.so 1.09
const int POS = 0x34, MOVE = 0x74, TURN = 0x80, COLOUR1 = 0x1A4, COLOUR2 = 0x1A5;
const uint32_t OFF_GARAGE = 0x4E, OFF_RENDER = 0x1B8;
const float MARKER_LIFT = 1.5f;   // metres above the floor: raise or lower the marker here
const int RESPRAY = 5;                             // garage type (+0)
const int OPENED = 1, CLOSING = 2, CLOSED = 0, HOLDS_CAR = 4;   // garage state (+1)
const int COUNT = 95, COLS = 10, ROWS = 10;        // colours defined by carcols.dat

static volatile bool isOpen;
static void* car;
static int slot;                                   // 0 = primary, 1 = secondary
static unsigned char sprayed[2];
static unsigned openedAt;
struct Shop { void* garage; bool used; unsigned stillSince; };
static Shop shops[16];

static unsigned nowMs() {
    timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000u + t.tv_nsec / 1000000u;
}

// ---- layout (shared by drawing and touch) ----
static float W() { return ScreenW(); }
static float H() { return ScreenH(); }
static float cellSize() {
    float w = W() * .42f / COLS, h = H() * .66f / ROWS;
    return w < h ? w : h;
}
static Rect cell(int i) {
    float s = cellSize(), x = W() * .03f + (i % COLS) * s, y = H() * .28f + (i / COLS) * s;
    return {x, y, x + s * .88f, y + s * .88f};
}
enum { TAB1, TAB2, BUY, BACK };
static Rect button(int b) {
    float s = cellSize();
    if (b <= TAB2) {                                     // primary / secondary colour
        float w = s * COLS / 2 - s * .1f, x = W() * .03f + b * (w + s * .2f);
        return {x, H() * .18f, x + w, H() * .26f};
    }
    float d = H() * .17f, x = W() * .5f + (b == BUY ? -1.15f : .15f) * d, y = H() * .77f;
    return {x, y, x + d, y + d};                         // round buttons, bottom middle
}
static bool hit(const Rect& r, int x, int y) { return x >= r.x1 && x <= r.x2 && y >= r.y1 && y <= r.y2; }

// ---- tiny 5x7 font, so the game's font system is not needed ----
static void text(const char* str, float x, float y, float px, const Rgba& c) {
    static const unsigned char G[][8] = {
        {'1', 4,12,4,4,4,4,14},      {'2', 14,17,1,2,4,8,31},     {'A', 14,17,17,31,17,17,17},
        {'B', 30,17,17,30,17,17,30}, {'C', 14,17,16,16,16,17,14}, {'K', 17,18,20,24,20,18,17},
        {'L', 16,16,16,16,16,16,31}, {'O', 14,17,17,17,17,17,14}, {'P', 30,17,17,30,16,16,16},
        {'R', 30,17,17,30,20,18,17}, {'S', 15,16,16,14,1,1,30},   {'T', 31,4,4,4,4,4,4},
        {'U', 17,17,17,17,17,17,14}, {'Y', 17,17,10,4,4,4,4},     {'$', 4,15,20,14,5,30,4},
        {'<', 2,6,14,30,14,6,2}};
    for (; *str; str++, x += 6 * px)
        for (auto& g : G) {
            if (g[0] != *str) continue;
            for (int r = 0; r < 7; r++)
                for (int k = 0; k < 5; k++) {            // one rectangle per run of pixels
                    if (!(g[r + 1] & (16 >> k))) continue;
                    int e = k; while (e < 4 && (g[r + 1] & (16 >> (e + 1)))) e++;
                    DrawRect({x + k * px, y + r * px, x + (e + 1) * px, y + (r + 1) * px}, c);
                    k = e;
                }
        }
}
static void centred(const char* str, const Rect& r, float px, const Rgba& c) {
    int n = 0; while (str[n]) n++;
    text(str, (r.x1 + r.x2 - (n * 6 - 1) * px) / 2, (r.y1 + r.y2 - 7 * px) / 2, px, c);
}
static void disc(const Rect& r, float radius, const Rgba& c) {
    float cx = (r.x1 + r.x2) / 2, cy = (r.y1 + r.y2) / 2, step = radius / 10;
    for (int i = -10; i < 10; i++) {
        float y = (i + .5f) * step, half = sqrtf(radius * radius - y * y);
        DrawRect({cx - half, cy + i * step, cx + half, cy + (i + 1) * step}, c);
    }
}
static void frame(const Rect& r, float t, const Rgba& c) {
    DrawRect({r.x1 - t, r.y1 - t, r.x2 + t, r.y2 + t}, c);
}

static void press(int x, int y);

// Reads both fingers every frame. Any change (down, move, up) counts; every action is repeat-safe.
struct Finger { int x, y, state; };
static Finger seen[2];
static Finger lastTap = {-1, -1, 0};
static void readFingers(bool act) {
    for (int i = 0; i < 2; i++) {
        Finger f = {0, 0, FingerState(i, 0)};
        float pressure = 0;
        FingerPos(i, &f.x, &f.y, &pressure);
        bool changed = f.x != seen[i].x || f.y != seen[i].y || f.state != seen[i].state;
        seen[i] = f;
        if (!changed || !act || !isOpen) continue;
        static int lines = 0;
        if (lines < 100) { lines++; logf_("finger %d x=%d y=%d state=%d", i, f.x, f.y, f.state); }
        lastTap = f;
        press(f.x, f.y);
    }
}

static void draw() {
    if (!isOpen) return;
    if (FindVehicle() != car) { isOpen = false; return; }   // left or lost the car
    readFingers(nowMs() - openedAt > 400);
    if (!isOpen) return;
    field<Vec>(car, MOVE) = {0, 0, 0};                      // hold the car still
    field<Vec>(car, TURN) = {0, 0, 0};

    const Rgba white = {255, 255, 255, 255}, black = {0, 0, 0, 255};
    float s = cellSize(), px = H() * .005f;
    DrawRect({0, 0, W(), H() * .07f}, black);               // hint bar, as in San Andreas
    text("TAP A COLOR    $  BUY    <  BACK", W() * .03f, H() * .018f, px, white);
    text("COLORS", W() * .03f, H() * .085f, H() * .011f, white);

    Rect first = cell(0), last = cell(COUNT - 1);
    float right = first.x1 + s * COLS;
    DrawRect({first.x1 - s * .2f, first.y1 - s * .2f, right + s * .08f, last.y2 + s * .2f}, {0, 0, 0, 215});

    for (int b = TAB1; b <= TAB2; b++) {
        Rect r = button(b);
        if (b == slot) frame(r, s * .08f, white);
        DrawRect(r, black);
        Rgba c = colours[field<unsigned char>(car, b ? COLOUR2 : COLOUR1)]; c.a = 255;
        DrawRect({r.x1 + (r.x2 - r.x1) * .3f, r.y1, r.x2, r.y2}, c);
        centred(b ? "2" : "1", {r.x1, r.y1, r.x1 + (r.x2 - r.x1) * .3f, r.y2}, px, white);
    }
    int current = field<unsigned char>(car, slot ? COLOUR2 : COLOUR1);
    for (int i = 0; i < COUNT; i++) {
        Rect r = cell(i);
        if (i == current) frame(r, s * .1f, white);
        Rgba c = colours[i]; c.a = 255;
        DrawRect(r, c);
    }
    for (int b = BUY; b <= BACK; b++) {
        Rect r = button(b);
        float radius = (r.x2 - r.x1) / 2;
        disc(r, radius, black);
        disc(r, radius * .86f, white);
        disc(r, radius * .76f, {40, 40, 40, 255});
        centred(b == BUY ? "$" : "<", r, radius / 8, white);
    }
    if (lastTap.x >= 0) {                                // yellow dot: where the game felt the finger
        float d = H() * .008f;
        DrawRect({lastTap.x - d, lastTap.y - d, lastTap.x + d, lastTap.y + d}, {255, 230, 0, 255});
    }
}

static void press(int x, int y) {
    if (FindVehicle() != car) { isOpen = false; return; }
    for (int i = 0; i < COUNT; i++)
        if (hit(cell(i), x, y)) { field<unsigned char>(car, slot ? COLOUR2 : COLOUR1) = i; return; }
    if (hit(button(TAB1), x, y)) slot = 0;
    else if (hit(button(TAB2), x, y)) slot = 1;
    else if (hit(button(BUY), x, y)) isOpen = false;
    else if (hit(button(BACK), x, y)) {                  // put the old colour back
        field<unsigned char>(car, COLOUR1) = sprayed[0];
        field<unsigned char>(car, COLOUR2) = sprayed[1];
        isOpen = false;
    }
}

static Shop* shopFor(void* g) {
    for (Shop& s : shops) {
        if (s.garage == g) return &s;
        if (!s.garage) { s.garage = g; return &s; }
    }
    return nullptr;
}
// Middle of the garage floor. Offsets read from CGarage::IsPointInsideGarage.
static Vec middle(void* g) {
    float l1 = field<float>(g, 0x3C) / 2, l2 = field<float>(g, 0x40) / 2;
    return {field<float>(g, 0x1C) + field<float>(g, 0x28) * l1 + field<float>(g, 0x30) * l2,
            field<float>(g, 0x20) + field<float>(g, 0x2C) * l1 + field<float>(g, 0x34) * l2,
            field<float>(g, 0x24)};
}

static void (*oGarageUpdate)(void*);
static void hGarageUpdate(void* g) {
    oGarageUpdate(g);
    if (field<unsigned char>(g, 0) != RESPRAY) return;
    Shop* shop = shopFor(g);
    if (!shop) return;
    int state = field<unsigned char>(g, 1);
    void* v = FindVehicle();
    bool inside = v && InsideGarage(g, field<Vec>(v, POS));
    if (!inside) { shop->used = false; shop->stillSince = 0; }   // car left: arm the marker again
    if (shop->used || isOpen || state == CLOSED || state == CLOSING) { shop->stillSince = 0; return; }

    Vec m = middle(g);
    bool found = false;                                  // search downwards from inside the garage
    float floor = GroundZ(m.x, m.y, m.z + 2.5f, &found);
    Vec mark = {m.x, m.y, (found ? floor : m.z) + MARKER_LIFT};
    PlaceMarker(0x56435400u + (shop - shops), 1, mark, 2.0f, 255, 100, 170, 200, 2048, .1f, 0);

    if (!inside || (state != OPENED && state != HOLDS_CAR)) { shop->stillSince = 0; return; }
    Vec p = field<Vec>(v, POS), speed = field<Vec>(v, MOVE);
    float dx = p.x - m.x, dy = p.y - m.y;
    if (dx * dx + dy * dy > 2.2f * 2.2f || speed.x * speed.x + speed.y * speed.y > .0004f) {
        shop->stillSince = 0;
        return;
    }
    if (!shop->stillSince) shop->stillSince = nowMs();
    if (nowMs() - shop->stillSince < 700) return;            // lets the normal respray start first
    car = v; slot = 0; shop->used = true;
    sprayed[0] = field<unsigned char>(v, COLOUR1);
    sprayed[1] = field<unsigned char>(v, COLOUR2);
    openedAt = nowMs();
    isOpen = true;
    lastTap = {-1, -1, 0};
    readFingers(false);
    logf_("menu open: screen %dx%d colours %d,%d", ScreenW(), ScreenH(), sprayed[0], sprayed[1]);
}

static void (*oRender2d)();
static void hRender2d() { oRender2d(); draw(); }

template <class T> static bool load(void* lib, T& out, const char* name) {
    out = (T)dlsym(lib, name);
    if (!out) logf_("missing symbol %s", name);
    return out != nullptr;
}

// A page of our own close to the game, so a BL can reach it. Each slot: ldr.w pc,[pc] ; address
static uint8_t* nearPage(uint32_t site) {
    for (uint32_t step = 1; step < 240; step++) {
        for (int dir = -1; dir <= 1; dir += 2) {
            void* want = (void*)((site + dir * (int)(step << 16)) & ~0xFFFFu);
            void* p = mmap(want, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (p == MAP_FAILED) continue;
            int32_t d = (int32_t)((uint32_t)p - site);
            if (d > -0xF00000 && d < 0xF00000) return (uint8_t*)p;
            munmap(p, 4096);
        }
    }
    return nullptr;
}

struct Patch { uint32_t site; void* mine; uint8_t code[4]; };

// Prepare everything first, so that nothing is changed unless every call site can be changed.
static bool prepare(Patch& p, uint8_t* page, int slot, uint32_t site, void* target, void* mine) {
    if (blTarget((const uint8_t*)site, site) != ((uint32_t)target & ~1u)) {
        logf_("unexpected code at call site %d", slot);
        return false;
    }
    uint8_t* v = page + slot * 8;
    const uint16_t jump[2] = {0xF8DF, 0xF000};
    uint32_t to = (uint32_t)mine;
    memcpy(v, jump, 4); memcpy(v + 4, &to, 4);
    __builtin___clear_cache((char*)v, (char*)v + 8);
    p.site = site;
    return blEncode(p.code, site, (uint32_t)v);
}

static bool writable(uint32_t site) {
    uint32_t size = sysconf(_SC_PAGESIZE), start = site & ~(size - 1);
    uint32_t len = ((site + 3) & ~(size - 1)) - start + size;
    return mprotect((void*)start, len, PROT_READ | PROT_WRITE | PROT_EXEC) == 0;
}
#endif

extern "C" void OnModLoad() {
#ifdef __arm__
    void* lib = dlopen("libGTAVC.so", RTLD_NOW);   // plain dlsym needs a dlopen handle
    if (!lib) { logf_("libGTAVC.so not found"); return; }
    void *update, *render, *updateAll, *idle;
    bool ok = true;
    ok &= load(lib, FindVehicle,  "_Z17FindPlayerVehiclev");
    ok &= load(lib, InsideGarage, "_ZN7CGarage19IsPointInsideGarageE7CVector");
    ok &= load(lib, DrawRect,     "_ZN9CSprite2d8DrawRectERK5CRectRK5CRGBA");
    ok &= load(lib, colours,      "_ZN17CVehicleModelInfo21ms_vehicleColourTableE");
    ok &= load(lib, ScreenW,      "_Z17OS_ScreenGetWidthv");
    ok &= load(lib, ScreenH,      "_Z18OS_ScreenGetHeightv");
    ok &= load(lib, FingerPos,    "_Z25LIB_PointerGetCoordinatesiPiS_Pf");
    ok &= load(lib, FingerState,  "_Z20LIB_PointerGetButtonii");
    ok &= load(lib, GroundZ,      "_ZN6CWorld21FindGroundZFor3DCoordEfffPb");
    ok &= load(lib, PlaceMarker,  "_ZN10C3dMarkers14PlaceMarkerSetEjtR7CVectorfhhhhtfs");
    ok &= load(lib, update,       "_ZN7CGarage6UpdateEv");
    ok &= load(lib, render,       "_Z13Render2dStuffv");
    ok &= load(lib, updateAll,    "_ZN8CGarages6UpdateEv");
    ok &= load(lib, idle,         "_Z4IdlePv");
    if (!ok) return;                 // wrong game version: change nothing

    oGarageUpdate = (void (*)(void*))update;
    oRender2d     = (void (*)())render;

    // Call sites, as offsets inside their calling function (libGTAVC.so 1.09)
    uint32_t a = (uint32_t)updateAll & ~1u, i = (uint32_t)idle & ~1u;
    const struct { uint32_t site; void* target; void* mine; } calls[] = {
        {a + OFF_GARAGE, update, (void*)hGarageUpdate},
        {i + OFF_RENDER, render, (void*)hRender2d},
    };
    const int N = sizeof(calls) / sizeof(calls[0]);
    uint8_t* page = nearPage(calls[0].site);
    if (!page) { logf_("no free memory near the game"); return; }
    Patch patches[N];
    for (int n = 0; n < N; n++)
        if (!prepare(patches[n], page, n, calls[n].site, calls[n].target, calls[n].mine)) return;
    for (int n = 0; n < N; n++)
        if (!writable(patches[n].site)) { logf_("cannot unlock call site %d", n); return; }
    for (int n = 0; n < N; n++) {
        memcpy((void*)patches[n].site, patches[n].code, 4);
        __builtin___clear_cache((char*)patches[n].site, (char*)patches[n].site + 4);
    }
    logf_("VCTranfender 0.6 loaded, %d call sites redirected", N);
#endif
}
