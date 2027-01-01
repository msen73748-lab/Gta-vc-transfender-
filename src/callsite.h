// Read and write Thumb-2 "BL" instructions (used to redirect single call sites).
#pragma once
#include <stdint.h>
#include <string.h>

// Target of the Thumb-2 BL or B.W (tail call) at `at` (bytes at `p`), or 0 if it is neither.
static inline uint32_t blTarget(const uint8_t* p, uint32_t at) {
    uint16_t h, l; memcpy(&h, p, 2); memcpy(&l, p + 2, 2);
    if ((h & 0xF800) != 0xF000 || (l & 0x9000) != 0x9000) return 0;
    uint32_t s = (h >> 10) & 1, i1 = !(((l >> 13) & 1) ^ s), i2 = !(((l >> 11) & 1) ^ s);
    uint32_t imm = (s << 24) | (i1 << 23) | (i2 << 22) | ((h & 0x3FF) << 12) | ((l & 0x7FF) << 1);
    if (s) imm |= 0xFE000000u;
    return at + 4 + imm;
}
// Writes "BL to" (or "B.W to" when link is false) as it must appear at address `at`. False if `to` is out of range (16 MB).
static inline bool blEncode(uint8_t* out, uint32_t at, uint32_t to, bool link = true) {
    int32_t d = (int32_t)((to & ~1u) - (at + 4));
    if (d < -(1 << 24) || d >= (1 << 24)) return false;
    uint32_t u = (uint32_t)d, s = (u >> 24) & 1;
    uint32_t j1 = (!((u >> 23) & 1)) ^ s, j2 = (!((u >> 22) & 1)) ^ s;
    uint16_t h = 0xF000 | (s << 10) | ((u >> 12) & 0x3FF);
    uint16_t l = (link ? 0xD000 : 0x9000) | (j1 << 13) | (j2 << 11) | ((u >> 1) & 0x7FF);
    memcpy(out, &h, 2); memcpy(out + 2, &l, 2);
    return true;
}
