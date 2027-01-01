#pragma once
#include "../cpu/registers.h"
#include "memory_type.h"
// Variable ranges only. Callers restrict DMA to addresses above 1 MiB.
static int mtrr_snapshot(MemoryTypes *m,unsigned bits){
    if(bits<32||bits>52)return 0;
    uint64_t def=cpu_counter(0x2ff);
    unsigned count=cpu_counter(0xfe)&255;
    if(!(def&0x800)||!type_valid(def&255)||count>CACHE_REGIONS)return 0;
    m->mask=((1ULL<<bits)-1)&~4095ULL;
    m->def=def&255;
    for(unsigned i=0;i<count;i++)
        if(!region_add(m,cpu_counter(0x200+2*i),cpu_counter(0x201+2*i)))return 0;
    return 1;
}
