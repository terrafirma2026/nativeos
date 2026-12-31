#pragma once
#include <stdint.h>
typedef struct { uint32_t a,b,c,d; } CpuId;
static CpuId cpu_leaf(uint32_t leaf,uint32_t sub){
    CpuId r;
    __asm__ volatile("cpuid":"=a"(r.a),"=b"(r.b),"=c"(r.c),"=d"(r.d)
                     :"a"(leaf),"c"(sub):"memory");
    return r;
}
static inline unsigned cpu_physical_bits(void){
    if(cpu_leaf(0x80000000,0).a<0x80000008)return 0;
    unsigned bits=cpu_leaf(0x80000008,0).a&255;
    return bits>=32&&bits<=52?bits:0;
}
static inline uint64_t cpu_counter(uint32_t reg){
    uint32_t a,d;
    __asm__ volatile("rdmsr":"=a"(a),"=d"(d):"c"(reg):"memory");
    return ((uint64_t)d<<32)|a;
}
