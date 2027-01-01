// VCTranfender 0.9 - choose your car colours at Pay 'n' Spray.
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

MYMOD(net.vctranfender, VCTranfender, 0.9, You)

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

#include <math.h>
#include "../upgrades/upgrades.h"
#include "../upgrades/nitro.h"
#include "../upgrades/nitro_icon.h"
static void*       (*FindVehicle)();
static void*       (*FindPed)();
static bool        (*InsideGarage)(void*, Vec);
static void        (*DrawRect)(const Rect&, const Rgba&);
static void*       (*GetPad)(int);
static void        (*SetWanted)(void*, int);
static void        (*FixCar)(void*);
static void        (*FixBike)(void*);
static void        (*MatrixUpdate)(void*);
static void        (*FrameUpdate)(void*);
static char*       players;          // CWorld::Players
static const unsigned char* focus;   // CWorld::PlayerInFocus
static const Rgba* colours;          // CVehicleModelInfo::ms_vehicleColourTable
static int         (*ScreenW)();
static int         (*ScreenH)();
static int         (*FingerPos)(int, int*, int*, float*);
static int         (*FingerState)(int, int);

template <class T> static T& field(void* o, int off) { return *(T*)((char*)o + off); }
// Offsets read from libGTAVC.so 1.09
const int POS = 0x34, MOVE = 0x74, TURN = 0x80, COLOUR1 = 0x1A4, COLOUR2 = 0x1A5;
const int HEALTH = 0x208, KIND = 0x2A0, CAR_FIRE = 0x564, BIKE_FIRE = 0x498;
const int PLAYER_SIZE = 0x174, MONEY = 0xA0, WANTED = 0x5F8, IGNORED = 30, PAD_LOCK = 0xF0;
const uint32_t OFF_GARAGE = 0x4E, OFF_RENDER = 0x1B8;
const uint32_t OFF_AFTERFADE = 0xC4, OFF_TOUCHUI = 0xD2, OFF_HUD = 0xEA, OFF_AFTERFADE2 = 0x0C;
const int RESPRAY = 5;                                        // garage type (+0)
const int CLOSED = 0, CLOSING = 2, OPENING = 3, HOLDS_CAR = 4; // garage state (+1)
const int COUNT = 95, COLS = 10;
const float SKY = 60.0f;                                      // metres the car is lifted
const int COLOUR_PRICE = 150, REPAIR_PRICE = 100;

enum Page { MAIN, COLOURS, REPAIR, UPGRADES };
static int pick = -1;             // selected row on the upgrade page
static bool isOpen, repaired;
static void* car;
static void* shop;               // garage running the menu
static void* served;             // garage just finished: must not close on the same visit
static Vec home;
static Page page;
static int slot;
static unsigned char owned[2];   // colours the player has paid for
static unsigned openedAt;

static unsigned nowMs() {
    timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000u + t.tv_nsec / 1000000u;
}
static unsigned char& paint(int n) { return field<unsigned char>(car, n ? COLOUR2 : COLOUR1); }
static int& money() { return *(int*)(players + *focus * PLAYER_SIZE + MONEY); }
static bool changed() { return paint(0) != owned[0] || paint(1) != owned[1]; }

// ---- car and garage ----
static void place(float lift) {
    Vec p = {home.x, home.y, home.z + lift};
    field<Vec>(car, POS) = p;
    field<Vec>(car, MOVE) = {0, 0, 0};
    field<Vec>(car, TURN) = {0, 0, 0};
    MatrixUpdate((char*)car + 4);
    FrameUpdate(car);
}
static void unlockControls() {       // undoes what the garage did while closing
    field<unsigned short>(GetPad(0), PAD_LOCK) &= ~4;
    void* ped = FindPed();
    if (ped) field<unsigned char>(field<void*>(ped, WANTED), IGNORED) &= ~1;
}
static void leave() {
    if (FindVehicle() == car) {
        paint(0) = owned[0]; paint(1) = owned[1];     // drop any unpaid preview
        place(0);
    }
    unlockControls();
    field<unsigned char>(shop, 1) = OPENING;          // skips the game's own respray
    served = shop;
    isOpen = false;
    logf_("menu closed");
}

// ---- layout ----
static float W() { return ScreenW(); }
static float H() { return ScreenH(); }
static float cellSize() {
    float w = W() * .40f / COLS, h = H() * .62f / 10;
    return w < h ? w : h;
}
static float panelW() { return cellSize() * COLS; }
static Rect row(int i) {                              // entries of the main list
    float x = W() * .03f, y = H() * (.20f + i * .12f);
    return {x, y, x + panelW(), y + H() * .10f};
}
static Rect tab(int b) {
    float w = panelW() / 2, x = W() * .03f + b * w;
    return {x + 4, H() * .18f, x + w - 4, H() * .26f};
}
static Rect cell(int i) {
    float s = cellSize(), x = W() * .03f + (i % COLS) * s, y = H() * .29f + (i / COLS) * s;
    return {x, y, x + s * .88f, y + s * .88f};
}
static Rect round_(bool buy) {
    float d = H() * .17f, x = W() * .5f + (buy ? -1.15f : .15f) * d, y = H() * .79f;
    return {x, y, x + d, y + d};
}
static bool hit(const Rect& r, int x, int y) { return x >= r.x1 && x <= r.x2 && y >= r.y1 && y <= r.y2; }

// ---- drawing ----
static void text(const char* str, float x, float y, float px, const Rgba& c) {
    static const unsigned char G[][8] = {
        {'0', 14,17,19,21,25,17,14}, {'1', 4,12,4,4,4,4,14},      {'2', 14,17,1,2,4,8,31},
        {'3', 30,1,1,14,1,1,30},     {'4', 2,6,10,18,31,2,2},     {'5', 31,16,30,1,1,17,14},
        {'6', 6,8,16,30,17,17,14},   {'7', 31,1,2,4,8,8,8},       {'8', 14,17,17,14,17,17,14},
        {'9', 14,17,17,15,1,2,12},   {'A', 14,17,17,31,17,17,17}, {'C', 14,17,16,16,16,17,14},
        {'D', 30,17,17,17,17,17,30}, {'E', 31,16,16,30,16,16,31}, {'H', 17,17,17,31,17,17,17},
        {'I', 14,4,4,4,4,4,14},      {'L', 16,16,16,16,16,16,31}, {'M', 17,27,21,21,17,17,17},
        {'N', 17,25,21,19,17,17,17}, {'O', 14,17,17,17,17,17,14}, {'P', 30,17,17,30,16,16,16},
        {'R', 30,17,17,30,20,18,17}, {'S', 15,16,16,14,1,1,30},   {'Y', 17,17,10,4,4,4,4},
        {'B', 30,17,17,30,17,17,30}, {'F', 31,16,16,30,16,16,16}, {'G', 14,17,16,23,17,17,15},
        {'K', 17,18,20,24,20,18,17}, {'T', 31,4,4,4,4,4,4},       {'U', 17,17,17,17,17,17,14},
        {'W', 17,17,17,21,21,27,17}, {'X', 17,17,10,4,10,17,17},  {'/', 1,1,2,4,8,16,16},
        {'$', 4,15,20,14,5,30,4},    {'<', 2,6,14,30,14,6,2}};
    for (; *str; str++, x += 6 * px)
        for (auto& g : G) {
            if (g[0] != *str) continue;
            for (int r = 0; r < 7; r++)
                for (int k = 0; k < 5; k++) {          // one rectangle per run of pixels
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
static void button(bool buy) {
    Rect r = round_(buy);
    float radius = (r.x2 - r.x1) / 2;
    disc(r, radius, {0, 0, 0, 255});
    disc(r, radius * .86f, {255, 255, 255, 255});
    disc(r, radius * .76f, {40, 40, 40, 255});
    centred(buy ? "$" : "<", r, radius / 8, {255, 255, 255, 255});
}

// ---- upgrade page ----
static int levelOf(int part) { upg::Car* c = upg::find(car); return c ? c->level[part] : 0; }
static int biasNow() { upg::Car* c = upg::find(car); return c ? c->bias : 0; }
static Rect upgradeRow(int i) {
    float x = W() * .03f, y = H() * (.20f + i * .11f);
    return {x, y, x + panelW() * 1.25f, y + H() * .095f};
}
static void pressUpgrades(int x, int y, bool buy, bool back) {
    if (back) { page = MAIN; return; }
    for (int i = 0; i < upg::PARTS; i++)
        if (hit(upgradeRow(i), x, y)) { pick = i; return; }
    if (hit(upgradeRow(upg::PARTS), x, y)) {                    // brake bias: free setting
        upg::Car* c = upg::take(car, nowMs());
        c->bias = (c->bias + 1) % 3;
        upg::apply(*c);
        return;
    }
    if (!buy || pick < 0) return;
    int level = levelOf(pick);
    if (level >= upg::MAX_LEVEL[pick] || money() < upg::PRICE[pick][level]) return;
    money() -= upg::PRICE[pick][level];
    upg::Car* c = upg::take(car, nowMs());
    c->level[pick]++;
    upg::apply(*c);
    logf_("upgrade part %d level %d", pick, c->level[pick]);
}
static void drawUpgrades(float px) {
    const Rgba white = {255, 255, 255, 255}, shade = {0, 0, 0, 215}, grey = {130, 130, 130, 255},
               red = {220, 60, 60, 255};
    const char* names[upg::PARTS] = {"ENGINE STAGE", "BRAKES", "TYRES", "NITRO"};
    char line[48];
    for (int i = 0; i <= upg::PARTS; i++) {
        Rect r = upgradeRow(i);
        if (i == pick) DrawRect({r.x1 - 4, r.y1 - 4, r.x2 + 4, r.y2 + 4}, white);
        DrawRect(r, i == pick ? Rgba{40, 40, 40, 255} : shade);
        Rgba c = white;
        if (i == upg::PARTS) {
            int b = biasNow();
            snprintf(line, sizeof(line), "BRAKE BIAS  %s", b == 1 ? "FRONT" : b == 2 ? "REAR" : "STOCK");
        } else {
            int level = levelOf(i);
            if (level >= upg::MAX_LEVEL[i]) {
                snprintf(line, sizeof(line), "%s %d/%d  MAX", names[i], level, upg::MAX_LEVEL[i]);
                c = grey;
            } else {
                snprintf(line, sizeof(line), "%s %d/%d  $%d", names[i], level, upg::MAX_LEVEL[i], upg::PRICE[i][level]);
                if (money() < upg::PRICE[i][level]) c = red;
            }
        }
        centred(line, r, px, c);
    }
}

// ---- input ----
static void press(int x, int y) {
    bool back = hit(round_(false), x, y), buy = hit(round_(true), x, y);
    if (page == MAIN) {
        if (back) leave();
        else if (hit(row(0), x, y)) { page = COLOURS; slot = 0; }
        else if (hit(row(1), x, y) && !repaired) page = REPAIR;
        else if (hit(row(2), x, y) && field<int>(car, KIND) == 0) { page = UPGRADES; pick = -1; }
    } else if (page == COLOURS) {
        for (int i = 0; i < COUNT; i++)
            if (hit(cell(i), x, y)) { paint(slot) = i; return; }      // preview only
        if (hit(tab(0), x, y)) slot = 0;
        else if (hit(tab(1), x, y)) slot = 1;
        else if (back) { paint(0) = owned[0]; paint(1) = owned[1]; page = MAIN; }
        else if (buy && changed() && money() >= COLOUR_PRICE) {
            money() -= COLOUR_PRICE;
            owned[0] = paint(0); owned[1] = paint(1);
            if (void* ped = FindPed()) SetWanted(ped, 0);             // new paint, no stars
            page = MAIN;
        }
    } else if (page == UPGRADES) {
        pressUpgrades(x, y, buy, back);
    } else {
        if (back) page = MAIN;
        else if (buy && !repaired && money() >= REPAIR_PRICE) {
            money() -= REPAIR_PRICE;
            bool bike = field<int>(car, KIND) == 5;
            field<float>(car, HEALTH) = 1000.0f;
            field<float>(car, bike ? BIKE_FIRE : CAR_FIRE) = 0;
            (bike ? FixBike : FixCar)(car);                           // colour and stars stay
            repaired = true;
            page = MAIN;
        }
    }
}
struct Finger { int x, y, state; };
static Finger seen[2];
static void readFingers(bool act) {
    for (int i = 0; i < 2 && isOpen; i++) {
        Finger f = {0, 0, FingerState(i, 0)};
        float pressure = 0;
        FingerPos(i, &f.x, &f.y, &pressure);
        bool down = f.state == 2 && seen[i].state != 2;    // 2 = the moment a finger lands
        seen[i] = f;
        if (down && act) press(f.x, f.y);
    }
}

static void draw() {
    if (!isOpen) return;
    if (FindVehicle() != car) { leave(); return; }
    readFingers(nowMs() - openedAt > 400);
    if (!isOpen) return;

    const Rgba white = {255, 255, 255, 255}, black = {0, 0, 0, 255}, red = {220, 60, 60, 255},
               grey = {120, 120, 120, 255}, green = {90, 200, 90, 255}, shade = {0, 0, 0, 215};
    float px = H() * .005f, big = H() * .009f, x = W() * .03f;
    text(page == COLOURS ? "COLORS" : page == REPAIR ? "REPAIR" : page == UPGRADES ? "UPGRADES" : "PAY N SPRAY", x, H() * .05f, big, white);

    char cash[24], price[24];
    snprintf(cash, sizeof(cash), "CASH $%d", money());
    text(cash, x, H() * .135f, px, green);

    if (page == MAIN) {
        const char* names[3] = {"COLORS  $150", repaired ? "REPAIR DONE" : "REPAIR  $100", "UPGRADES"};
        int rows = field<int>(car, KIND) == 0 ? 3 : 2;        // upgrades are for cars only
        for (int i = 0; i < rows; i++) {
            Rect r = row(i);
            DrawRect(r, shade);
            centred(names[i], r, px, i == 1 && repaired ? grey : white);
        }
    } else if (page == COLOURS) {
        for (int b = 0; b < 2; b++) {
            Rect r = tab(b);
            if (b == slot) DrawRect({r.x1 - 4, r.y1 - 4, r.x2 + 4, r.y2 + 4}, white);
            Rgba c = colours[paint(b)]; c.a = 255;
            DrawRect(r, c);
            Rect tag = {r.x1, r.y1, r.x1 + (r.x2 - r.x1) * .3f, r.y2};
            DrawRect(tag, black);
            centred(b ? "2" : "1", tag, px, white);
        }
        float s = cellSize();
        for (int i = 0; i < COUNT; i++) {
            Rect r = cell(i);
            if (i == paint(slot)) DrawRect({r.x1 - s * .1f, r.y1 - s * .1f, r.x2 + s * .1f, r.y2 + s * .1f}, white);
            Rgba c = colours[i]; c.a = 255;
            DrawRect(r, c);
        }
    }
    if (page == UPGRADES) {
        drawUpgrades(px);
        button(true);
    } else if (page != MAIN) {
        int cost = page == COLOURS ? COLOUR_PRICE : REPAIR_PRICE;
        bool poor = money() < cost;
        snprintf(price, sizeof(price), poor ? "NO MONEY $%d" : "PRICE $%d", cost);
        Rect tagLine = {W() * .5f - H() * .25f, H() * .72f, W() * .5f + H() * .25f, H() * .78f};
        DrawRect(tagLine, shade);
        centred(price, tagLine, px, poor ? red : white);
        button(true);
    }
    button(false);
}

// ---- game call sites ----
static void (*oGarageUpdate)(void*);
static void hGarageUpdate(void* g) {
    if (field<unsigned char>(g, 0) != RESPRAY) { oGarageUpdate(g); return; }
    if (isOpen && g == shop) {                 // door stays shut while the menu is open
        if (FindVehicle() == car) place(SKY);
        else leave();
        return;
    }
    void* v = FindVehicle();
    bool inside = v && InsideGarage(g, field<Vec>(v, POS));
    int kind = v ? field<int>(v, KIND) : -1;
    if (!isOpen && inside && field<unsigned char>(g, 1) == CLOSED && (kind == 0 || kind == 5)) {
        car = v; shop = g; home = field<Vec>(v, POS);
        page = MAIN; slot = 0; repaired = false;
        owned[0] = paint(0); owned[1] = paint(1);
        openedAt = nowMs();
        isOpen = true;
        readFingers(false);
        place(SKY);
        logf_("menu open: screen %dx%d cash %d", ScreenW(), ScreenH(), money());
        return;
    }
    oGarageUpdate(g);
    if (served != g) return;
    if (!inside) served = nullptr;
    else if (field<unsigned char>(g, 1) == CLOSING) {   // never close twice on one visit
        field<unsigned char>(g, 1) = HOLDS_CAR;
        unlockControls();
    }
}

// HUD, help text and touch buttons are hidden while the menu is open.
static void (*oAfterFade)();
static void (*oHud)();
static void (*oTouchUi)(void*);
static void hAfterFade() { if (!isOpen) oAfterFade(); }
static void hHud() { if (!isOpen) oHud(); }
static void hTouchUi(void* self) { if (!isOpen) oTouchUi(self); }
static void (*oRender2d)();
// Nitro button, shown while driving a car that has bought it. One tap starts the boost and a
// second tap stops it: the game only reads two fingers, so holding a third one would not work.
static unsigned frameTime;
static bool boosting;
static int nitroWas[2];
static void driveNitro() {
    unsigned now = nowMs();
    float seconds = (now - frameTime) / 1000.0f;
    frameTime = now;
    if (seconds > .1f) seconds = .1f;                 // first frame, or back from pause
    void* v = FindVehicle();
    upg::Car* c = v ? upg::find(v) : nullptr;
    if (!c || !c->level[upg::NITRO]) { boosting = false; return; }
    c->used = now;                                    // keep the car being driven
    float d = H() * .20f;
    Rect r = {W() * .5f - d / 2, H() * .76f, W() * .5f + d / 2, H() * .76f + d};
    for (int i = 0; i < 2; i++) {
        int state = FingerState(i, 0), x = 0, y = 0;
        float pressure = 0;
        FingerPos(i, &x, &y, &pressure);
        bool tapped = state == 2 && nitroWas[i] != 2;
        nitroWas[i] = state;
        if (tapped && hit(r, x, y)) {
            boosting = !boosting && nitro::tank > .15f;
            logf_("nitro %s, tank %d%%", boosting ? "on" : "off", (int)(nitro::tank * 100));
        }
    }
    nitro::update(v, boosting, seconds);
    if (nitro::tank <= 0) boosting = false;

    disc(r, d / 2, {0, 0, 0, 160});
    disc(r, d * .46f, boosting ? Rgba{40, 130, 255, 230} : Rgba{70, 70, 70, 190});
    float px = d * .82f / nitro::ICON_W;
    float x0 = (r.x1 + r.x2 - nitro::ICON_W * px) / 2, y0 = (r.y1 + r.y2 - nitro::ICON_H * px) / 2;
    const Rgba ink[2] = {{0, 0, 0, 255}, {255, 255, 255, 255}};
    for (auto& run : nitro::ICON)
        DrawRect({x0 + run[0] * px, y0 + run[1] * px, x0 + (run[0] + run[2]) * px, y0 + (run[1] + 1) * px},
                 ink[run[3]]);
    DrawRect({r.x1, r.y1 - d * .12f, r.x2, r.y1 - d * .05f}, {0, 0, 0, 160});       // tank gauge
    DrawRect({r.x1, r.y1 - d * .12f, r.x1 + d * nitro::tank, r.y1 - d * .05f}, {60, 150, 255, 255});
}
static void hRender2d() {
    oRender2d();
    if (isOpen) { draw(); frameTime = nowMs(); }
    else driveNitro();
}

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
    bool link = ((const uint8_t*)site)[3] & 0x40;      // keep a tail call a tail call
    return blEncode(p.code, site, (uint32_t)v, link);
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
    void *update, *render, *updateAll, *idle, *afterFade, *afterFade2, *hud, *touchUi;
    bool ok = true;
    ok &= load(lib, FindVehicle,  "_Z17FindPlayerVehiclev");
    ok &= load(lib, FindPed,      "_Z13FindPlayerPedv");
    ok &= load(lib, InsideGarage, "_ZN7CGarage19IsPointInsideGarageE7CVector");
    ok &= load(lib, DrawRect,     "_ZN9CSprite2d8DrawRectERK5CRectRK5CRGBA");
    ok &= load(lib, GetPad,       "_ZN4CPad6GetPadEi");
    ok &= load(lib, SetWanted,    "_ZN10CPlayerPed14SetWantedLevelEi");
    ok &= load(lib, FixCar,       "_ZN11CAutomobile3FixEv");
    ok &= load(lib, FixBike,      "_ZN5CBike3FixEv");
    ok &= load(lib, MatrixUpdate, "_ZN7CMatrix8UpdateRWEv");
    ok &= load(lib, FrameUpdate,  "_ZN7CEntity13UpdateRwFrameEv");
    ok &= load(lib, players,      "_ZN6CWorld7PlayersE");
    ok &= load(lib, focus,        "_ZN6CWorld13PlayerInFocusE");
    ok &= load(lib, colours,      "_ZN17CVehicleModelInfo21ms_vehicleColourTableE");
    ok &= load(lib, ScreenW,      "_Z17OS_ScreenGetWidthv");
    ok &= load(lib, ScreenH,      "_Z18OS_ScreenGetHeightv");
    ok &= load(lib, FingerPos,    "_Z25LIB_PointerGetCoordinatesiPiS_Pf");
    ok &= load(lib, FingerState,  "_Z20LIB_PointerGetButtonii");
    ok &= load(lib, update,       "_ZN7CGarage6UpdateEv");
    ok &= load(lib, updateAll,    "_ZN8CGarages6UpdateEv");
    ok &= load(lib, render,       "_Z13Render2dStuffv");
    ok &= load(lib, idle,         "_Z4IdlePv");
    ok &= load(lib, afterFade,    "_ZN4CHud13DrawAfterFadeEv");
    ok &= load(lib, afterFade2,   "_Z22Render2dStuffAfterFadev");
    ok &= load(lib, hud,          "_ZN4CHud4DrawEv");
    ok &= load(lib, touchUi,      "_ZN11Touchscreen6RenderEv");
    ok &= load(lib, upg::initGears, "_ZN13cTransmission14InitGearRatiosEv");
    if (!ok) return;                 // wrong game version: change nothing

    oGarageUpdate = (void (*)(void*))update;
    oRender2d     = (void (*)())render;
    oAfterFade    = (void (*)())afterFade;
    oHud          = (void (*)())hud;
    oTouchUi      = (void (*)(void*))touchUi;

    // Call sites, as offsets inside their calling function (libGTAVC.so 1.09)
    uint32_t a = (uint32_t)updateAll & ~1u, i = (uint32_t)idle & ~1u;
    uint32_t r = (uint32_t)render & ~1u, f = (uint32_t)afterFade2 & ~1u;
    const struct { uint32_t site; void* target; void* mine; } calls[] = {
        {a + OFF_GARAGE,     update,    (void*)hGarageUpdate},
        {i + OFF_RENDER,     render,    (void*)hRender2d},
        {r + OFF_AFTERFADE,  afterFade, (void*)hAfterFade},
        {r + OFF_TOUCHUI,    touchUi,   (void*)hTouchUi},
        {r + OFF_HUD,        hud,       (void*)hHud},
        {f + OFF_AFTERFADE2, afterFade, (void*)hAfterFade},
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
    logf_("VCTranfender 0.9 loaded, %d call sites redirected", N);
#endif
}
