// Host test: g++ -std=c++17 tests/test.cpp -o test && ./test
#include <stdio.h>
#include "../src/callsite.h"
int main(){int bad=0;
{const uint8_t o[4]={253,247,241,255};uint8_t n[4];bad+=blTarget(o,0xf5e9a)!=0xf3e80;bad+=!blEncode(n,0xf5e9a,0xf3e80)||memcmp(n,o,4);}
{const uint8_t o[4]={255,247,112,254};uint8_t n[4];bad+=blTarget(o,0x14ee6c)!=0x14eb50;bad+=!blEncode(n,0x14ee6c,0x14eb50)||memcmp(n,o,4);}
{const uint8_t o[4]={254,247,220,254};uint8_t n[4];bad+=blTarget(o,0x31ac30)!=0x3199ec;bad+=!blEncode(n,0x31ac30,0x3199ec)||memcmp(n,o,4);}
{const uint8_t o[4]={254,247,123,254};uint8_t n[4];bad+=blTarget(o,0x31acf2)!=0x3199ec;bad+=!blEncode(n,0x31acf2,0x3199ec)||memcmp(n,o,4);}
{const uint8_t o[4]={254,247,109,254};uint8_t n[4];bad+=blTarget(o,0x31ad0e)!=0x3199ec;bad+=!blEncode(n,0x31ad0e,0x3199ec)||memcmp(n,o,4);}
{const uint8_t o[4]={254,247,96,254};uint8_t n[4];bad+=blTarget(o,0x31ad28)!=0x3199ec;bad+=!blEncode(n,0x31ad28,0x3199ec)||memcmp(n,o,4);}
{const uint8_t o[4]={254,247,84,254};uint8_t n[4];bad+=blTarget(o,0x31ad40)!=0x3199ec;bad+=!blEncode(n,0x31ad40,0x3199ec)||memcmp(n,o,4);}
uint32_t at=0xB5000000;for(int d=-0xFFFFF0;d<0xFFFFF0;d+=4094){uint8_t n[4];uint32_t to=at+4+d;bad+=!blEncode(n,at,to)||blTarget(n,at)!=to;}
printf("BL test failures: %d\n",bad);return bad;}
