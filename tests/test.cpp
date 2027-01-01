// Host test: g++ -std=c++17 tests/test.cpp -o test && ./test
// Checks the BL helpers against the original instructions of GTA VC 1.09.
#include <stdio.h>
#include "../src/callsite.h"
int main(){int bad=0;
{const uint8_t o[4]={253,247,241,255};uint8_t n[4];bad+=blTarget(o,0xf5e9a)!=0xf3e80;bad+=!blEncode(n,0xf5e9a,0xf3e80,o[3]&0x40)||memcmp(n,o,4);}
{const uint8_t o[4]={255,247,112,254};uint8_t n[4];bad+=blTarget(o,0x14ee6c)!=0x14eb50;bad+=!blEncode(n,0x14ee6c,0x14eb50,o[3]&0x40)||memcmp(n,o,4);}
{const uint8_t o[4]={157,240,6,255};uint8_t n[4];bad+=blTarget(o,0x14ec14)!=0x1eca24;bad+=!blEncode(n,0x14ec14,0x1eca24,o[3]&0x40)||memcmp(n,o,4);}
{const uint8_t o[4]={211,240,69,186};uint8_t n[4];bad+=blTarget(o,0x14ec22)!=0x2220b0;bad+=!blEncode(n,0x14ec22,0x2220b0,o[3]&0x40)||memcmp(n,o,4);}
{const uint8_t o[4]={153,240,29,251};uint8_t n[4];bad+=blTarget(o,0x14ec3a)!=0x1e8278;bad+=!blEncode(n,0x14ec3a,0x1e8278,o[3]&0x40)||memcmp(n,o,4);}
{const uint8_t o[4]={157,240,192,254};uint8_t n[4];bad+=blTarget(o,0x14eca0)!=0x1eca24;bad+=!blEncode(n,0x14eca0,0x1eca24,o[3]&0x40)||memcmp(n,o,4);}
printf("BL test failures: %d\n",bad);return bad;}
