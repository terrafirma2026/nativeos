#pragma once
#include "gpt.h"
// Only primary partitions. Never treat an extended or hybrid map as free space.
static int mbr_valid(const uint8_t *b,uint64_t blocks){
    if(!b||blocks>UINT32_MAX||u16le(b+510)!=0xaa55)return 0;
    unsigned active=0,used=0;
    for(const uint8_t *e=b+446;e<b+510;e+=16){
        if(dp_zero(e,16))continue;
        if(e[0]!=0&&e[0]!=128)return 0;
        active+=e[0]!=0;
        unsigned t=e[4];
        if(!t||t==5||t==15||t==0x85||t==0xee||t==0x42||t==0xfd)return 0;
        uint64_t a=u32le(e+8),n=u32le(e+12);
        if(a<63||!n||a+n>blocks)return 0;
        for(const uint8_t *r=b+446;r<e;r+=16){
            uint64_t x=u32le(r+8);
            if(r[4]&&x<a+n&&a<x+u32le(r+12))return 0;
        }
        used++;
    }
    return used&&active<=1;
}
