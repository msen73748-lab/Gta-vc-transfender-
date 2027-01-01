// Performance upgrades. Each upgraded car gets a private copy of its handling data,
// so other cars of the same model stay stock. Edit the numbers below to rebalance.
#pragma once
#include <stdint.h>
#include <string.h>

namespace upg {

enum Part { ENGINE, BRAKES, TYRES, NITRO, PARTS };
const int MAX_LEVEL[PARTS] = {4, 3, 3, 1};
const int PRICE[PARTS][4]  = {{500, 1000, 2000, 3500}, {300, 600, 900}, {300, 600, 900}, {1000}};
// multipliers, level 0 = stock
const float ACCEL[5] = {1.00f, 1.12f, 1.25f, 1.40f, 1.55f};
const float SPEED[5] = {1.00f, 1.06f, 1.12f, 1.18f, 1.25f};
const float BRAKE[4] = {1.00f, 1.20f, 1.40f, 1.60f};
const float GRIP[4]  = {1.00f, 1.08f, 1.16f, 1.25f};
const float BIAS_FRONT = 0.65f, BIAS_REAR = 0.35f;

// Offsets in libGTAVC.so 1.09 (32-bit)
const int CAR_HANDLING = 0x124;                          // CVehicle -> tHandlingData*
const int TRACTION = 0x30, TRANSMISSION = 0x34, ENGINE_ACCEL = 0x80, TOP_SPEED = 0x84,
          TOP_SPEED2 = 0x88, BRAKE_DECEL = 0x94, BRAKE_BIAS = 0x98;
const int COPY = 0x100;                                  // covers the whole structure

struct Car {
    void* car; const uint8_t* stock; unsigned used;
    int level[PARTS]; int bias;                          // bias: 0 stock, 1 front, 2 rear
    alignas(8) uint8_t data[COPY];
};
static Car cars[16];
static void (*initGears)(void* transmission);            // cTransmission::InitGearRatios

static inline const uint8_t*& handlingOf(void* car) { return *(const uint8_t**)((char*)car + CAR_HANDLING); }

// The upgrade record of a car, or nullptr. A reused memory slot no longer points at our copy.
static inline Car* find(void* car) {
    for (Car& c : cars)
        if (c.car == car && handlingOf(car) == c.data) return &c;
    return nullptr;
}
static inline Car* take(void* car, unsigned now) {
    if (Car* c = find(car)) { c->used = now; return c; }
    Car* c = &cars[0];
    for (Car& k : cars) if (k.used < c->used) c = &k;    // free, else the oldest
    if (c->car && handlingOf(c->car) == c->data) handlingOf(c->car) = c->stock;
    const uint8_t* stock = handlingOf(car);
    memset(c, 0, sizeof(*c));
    c->car = car; c->stock = stock; c->used = now;
    memcpy(c->data, stock, COPY);
    handlingOf(car) = c->data;
    return c;
}
static inline float& value(uint8_t* data, int off) { return *(float*)(data + off); }

// Always recalculated from stock, so upgrades never stack twice.
static inline void apply(Car& c) {
    uint8_t stock[COPY];
    memcpy(stock, c.stock, COPY);
    value(c.data, ENGINE_ACCEL) = value(stock, ENGINE_ACCEL) * ACCEL[c.level[ENGINE]];
    value(c.data, TOP_SPEED)    = value(stock, TOP_SPEED)    * SPEED[c.level[ENGINE]];
    value(c.data, TOP_SPEED2)   = value(stock, TOP_SPEED2)   * SPEED[c.level[ENGINE]];
    value(c.data, BRAKE_DECEL)  = value(stock, BRAKE_DECEL)  * BRAKE[c.level[BRAKES]];
    value(c.data, TRACTION)     = value(stock, TRACTION)     * GRIP[c.level[TYRES]];
    value(c.data, BRAKE_BIAS)   = c.bias == 1 ? BIAS_FRONT : c.bias == 2 ? BIAS_REAR : value(stock, BRAKE_BIAS);
    if (initGears) initGears(c.data + TRANSMISSION);
}

}  // namespace upg
