// VCTranfender 0.1 - choose your car colours at Pay 'n' Spray.
// GTA: Vice City Android 1.09, 32-bit (armeabi-v7a) only.
#include <mod/amlmod.h>
#include <dlfcn.h>
#include <time.h>
#include <stdarg.h>
#include <stdio.h>

MYMOD(net.vctranfender, VCTranfender, 0.1, You)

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
static void        (*DrawRect)(const Rect&, const Rgba&);
static const Rgba* colours;          // CVehicleModelInfo::ms_vehicleColourTable
static const int*  rsGlobal;         // [1] = screen width, [2] = screen height

template <class T> static T& field(void* o, int off) { return *(T*)((char*)o + off); }
// Offsets checked against libGTAVC.so 1.09
const int POS = 0x34, MOVE = 0x74, TURN = 0x80, COLOUR1 = 0x1A4, COLOUR2 = 0x1A5;
const int RESPRAY = 5, CLOSED = 0;                 // garage type (+0) and state (+1)
const int COUNT = 95, COLS = 10, ROWS = 10;        // colours defined by carcols.dat

static volatile bool isOpen;
static void* car;
static int slot;                                   // 0 = primary, 1 = secondary
static unsigned char sprayed[2];
static unsigned lastDraw;

static unsigned nowMs() {
    timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000u + t.tv_nsec / 1000000u;
}

// ---- layout (shared by drawing and touch) ----
static float cellSize() {
    float w = rsGlobal[1] * .46f / COLS, h = rsGlobal[2] * .68f / ROWS;
    return w < h ? w : h;
}
static Rect cell(int i) {
    float s = cellSize(), x = rsGlobal[1] * .03f + (i % COLS) * s, y = rsGlobal[2] * .16f + (i / COLS) * s;
    return {x, y, x + s * .9f, y + s * .9f};
}
enum { TAB1, TAB2, OK, CANCEL };
static Rect button(int b) {
    float s = cellSize(), w = s * COLS / 2 - s * .1f;
    float x = rsGlobal[1] * .03f + (b % 2) * (w + s * .2f);
    float y = b < OK ? rsGlobal[2] * .04f : rsGlobal[2] * .16f + ROWS * s + s * .1f;
    return {x, y, x + w, y + rsGlobal[2] * .09f};
}
static bool hit(const Rect& r, int x, int y) { return x >= r.x1 && x <= r.x2 && y >= r.y1 && y <= r.y2; }

// ---- tiny 5x7 font, so the game's font system is not needed ----
static void glyph(char c, float x, float y, float px) {
    static const unsigned char G[][8] = {
        {'1', 4,12,4,4,4,4,14}, {'2', 14,17,1,2,4,8,31}, {'O', 14,17,17,17,17,17,14},
        {'K', 17,18,20,24,20,18,17}, {'X', 17,17,10,4,10,17,17}};
    Rgba white = {255, 255, 255, 255};
    for (auto& g : G) {
        if (g[0] != c) continue;
        for (int r = 0; r < 7; r++)
            for (int k = 0; k < 5; k++)
                if (g[r + 1] & (16 >> k))
                    DrawRect({x + k * px, y + r * px, x + (k + 1) * px, y + (r + 1) * px}, white);
    }
}
static void label(const char* s, const Rect& r) {
    int n = 0; while (s[n]) n++;
    float px = (r.y2 - r.y1) / 11, x = (r.x1 + r.x2) / 2 - (n * 6 - 1) * px / 2;
    for (int i = 0; i < n; i++) glyph(s[i], x + i * 6 * px, r.y1 + 2 * px, px);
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

    float s = cellSize();
    Rect first = cell(0);
    DrawRect({first.x1 - s * .2f, 0, first.x1 + s * (COLS + .1f), (float)rsGlobal[2]}, {0, 0, 0, 190});
    for (int b = TAB1; b <= CANCEL; b++) {
        Rect r = button(b);
        if (b == slot) frame(r, s * .08f, {255, 255, 255, 255});
        Rgba fill = {60, 60, 60, 255};
        if (b <= TAB2) fill = colours[field<unsigned char>(car, b ? COLOUR2 : COLOUR1)];
        if (b == OK) fill = {30, 130, 50, 255};
        if (b == CANCEL) fill = {150, 30, 30, 255};
        fill.a = 255;
        DrawRect(r, fill);
        Rect tag = {r.x1, r.y1, r.x1 + (r.x2 - r.x1) * .3f, r.y2};
        if (b <= TAB2) DrawRect(tag, {0, 0, 0, 255});       // dark tag keeps the digit readable
        label(b == TAB1 ? "1" : b == TAB2 ? "2" : b == OK ? "OK" : "X", b <= TAB2 ? tag : r);
    }
    int current = field<unsigned char>(car, slot ? COLOUR2 : COLOUR1);
    for (int i = 0; i < COUNT; i++) {
        Rect r = cell(i);
        if (i == current) frame(r, s * .08f, {255, 255, 255, 255});
        Rgba c = colours[i]; c.a = 255;
        DrawRect(r, c);
    }
}

// Every action is repeat-safe, so it does not matter which touch event type arrives.
static void press(int x, int y) {
    if (FindVehicle() != car) { isOpen = false; return; }
    for (int i = 0; i < COUNT; i++)
        if (hit(cell(i), x, y)) { field<unsigned char>(car, slot ? COLOUR2 : COLOUR1) = i; return; }
    if (hit(button(TAB1), x, y)) slot = 0;
    else if (hit(button(TAB2), x, y)) slot = 1;
    else if (hit(button(OK), x, y)) isOpen = false;
    else if (hit(button(CANCEL), x, y)) {               // keep the colour the game sprayed
        field<unsigned char>(car, COLOUR1) = sprayed[0];
        field<unsigned char>(car, COLOUR2) = sprayed[1];
        isOpen = false;
    }
}

static void (*oGarageUpdate)(void*);
static void hGarageUpdate(void* g) {
    unsigned char type = field<unsigned char>(g, 0), before = field<unsigned char>(g, 1);
    oGarageUpdate(g);
    if (type != RESPRAY || before != CLOSED || field<unsigned char>(g, 1) == CLOSED) return;
    void* v = FindVehicle();
    if (!v || !InsideGarage(g, field<Vec>(v, POS))) return;
    car = v; slot = 0;
    sprayed[0] = field<unsigned char>(v, COLOUR1);
    sprayed[1] = field<unsigned char>(v, COLOUR2);
    lastDraw = nowMs();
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
        press(x, y);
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
    void* lib = aml->GetLibHandle("libGTAVC.so");
    if (!lib) { logf_("libGTAVC.so not found"); return; }
    void *update, *render, *touch;
    bool ok = true;
    ok &= load(lib, FindVehicle,  "_Z17FindPlayerVehiclev");
    ok &= load(lib, InsideGarage, "_ZN7CGarage19IsPointInsideGarageE7CVector");
    ok &= load(lib, DrawRect,     "_ZN9CSprite2d8DrawRectERK5CRectRK5CRGBA");
    ok &= load(lib, colours,      "_ZN17CVehicleModelInfo21ms_vehicleColourTableE");
    ok &= load(lib, rsGlobal,     "RsGlobal");
    ok &= load(lib, update,       "_ZN7CGarage6UpdateEv");
    ok &= load(lib, render,       "_Z13Render2dStuffv");
    ok &= load(lib, touch,        "_Z14AND_TouchEventiiii");
    if (!ok) return;                 // wrong game version: change nothing
    aml->Hook(update, (void*)hGarageUpdate, (void**)&oGarageUpdate);
    aml->Hook(render, (void*)hRender2d,     (void**)&oRender2d);
    aml->Hook(touch,  (void*)hTouch,        (void**)&oTouch);
    logf_("VCTranfender loaded");
#endif
}
