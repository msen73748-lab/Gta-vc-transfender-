// VCTranfender 0.2 - choose your car colours at Pay 'n' Spray.
// GTA: Vice City Android 1.09, 32-bit (armeabi-v7a) only.
#include <mod/amlmod.h>
#include <dlfcn.h>
#include <time.h>
#include <stdarg.h>
#include <stdio.h>

MYMOD(net.vctranfender, VCTranfender, 0.2, You)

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
static void        (*PlaceMarker)(unsigned, unsigned short, Vec&, float, unsigned char, unsigned char,
                                  unsigned char, unsigned char, unsigned short, float, short);
#include <math.h>
static void        (*DrawRect)(const Rect&, const Rgba&);
static const Rgba* colours;          // CVehicleModelInfo::ms_vehicleColourTable
static const int*  rsGlobal;         // [1] = screen width, [2] = screen height

template <class T> static T& field(void* o, int off) { return *(T*)((char*)o + off); }
// Offsets checked against libGTAVC.so 1.09
const int POS = 0x34, MOVE = 0x74, TURN = 0x80, COLOUR1 = 0x1A4, COLOUR2 = 0x1A5;
const int RESPRAY = 5;                             // garage type (+0)
const int OPENED = 1, CLOSING = 2, CLOSED = 0, HOLDS_CAR = 4;   // garage state (+1)
const int COUNT = 95, COLS = 10, ROWS = 10;        // colours defined by carcols.dat

static volatile bool isOpen;
static void* car;
static int slot;                                   // 0 = primary, 1 = secondary
static unsigned char sprayed[2];
static unsigned lastDraw, openedAt;
struct Shop { void* garage; bool used; unsigned stillSince; };
static Shop shops[16];

static unsigned nowMs() {
    timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000u + t.tv_nsec / 1000000u;
}

// ---- layout (shared by drawing and touch) ----
static float W() { return rsGlobal[1]; }
static float H() { return rsGlobal[2]; }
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
    float d = H() * .17f, x = W() - (b == BUY ? 2.4f : 1.25f) * d, y = H() * .77f;
    return {x, y, x + d, y + d};                         // round buttons, bottom right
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

static void draw() {
    if (!isOpen) return;
    if (FindVehicle() != car) { isOpen = false; return; }   // left or lost the car
    lastDraw = nowMs();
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
    PlaceMarker(0x56435400u + (shop - shops), 1 /* cylinder */, m, 2.0f, 255, 100, 170, 200, 2048, .1f, 0);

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
    openedAt = lastDraw = nowMs();
    isOpen = true;
    logf_("menu open: screen %dx%d colours %d,%d", rsGlobal[1], rsGlobal[2], sprayed[0], sprayed[1]);
}

static void (*oRender2d)();
static void hRender2d() { oRender2d(); draw(); }

static void (*oTouch)(int, int, int, int);
static void hTouch(int type, int finger, int x, int y) {
    // If the menu is not being drawn (pause screen), leave the game alone.
    if (isOpen && nowMs() - lastDraw < 500) {
        logf_("touch type=%d finger=%d x=%d y=%d", type, finger, x, y);
        if (type == 2 && nowMs() - openedAt > 400) press(x, y);   // 2 = finger down
        if (type != 1) return;      // releases still reach the game, so no button sticks
    }
    oTouch(type, finger, x, y);
}

template <class T> static bool load(void* lib, T& out, const char* name) {
    out = (T)dlsym(lib, name);
    if (!out) logf_("missing symbol %s", name);
    return out != nullptr;
}
#endif

extern "C" void OnModLoad() {
#ifdef __arm__
    void* lib = dlopen("libGTAVC.so", RTLD_NOW);   // plain dlsym needs a dlopen handle
    if (!lib) { logf_("libGTAVC.so not found"); return; }
    void *update, *render, *touch;
    bool ok = true;
    ok &= load(lib, FindVehicle,  "_Z17FindPlayerVehiclev");
    ok &= load(lib, InsideGarage, "_ZN7CGarage19IsPointInsideGarageE7CVector");
    ok &= load(lib, DrawRect,     "_ZN9CSprite2d8DrawRectERK5CRectRK5CRGBA");
    ok &= load(lib, colours,      "_ZN17CVehicleModelInfo21ms_vehicleColourTableE");
    ok &= load(lib, rsGlobal,     "RsGlobal");
    ok &= load(lib, PlaceMarker,  "_ZN10C3dMarkers14PlaceMarkerSetEjtR7CVectorfhhhhtfs");
    ok &= load(lib, update,       "_ZN7CGarage6UpdateEv");
    ok &= load(lib, render,       "_Z13Render2dStuffv");
    ok &= load(lib, touch,        "_Z14AND_TouchEventiiii");
    if (!ok) return;                 // wrong game version: change nothing
    aml->Hook(update, (void*)hGarageUpdate, (void**)&oGarageUpdate);
    aml->Hook(render, (void*)hRender2d,     (void**)&oRender2d);
    aml->Hook(touch,  (void*)hTouch,        (void**)&oTouch);
    logf_("VCTranfender 0.2 loaded, all symbols found");
#endif
}
 
