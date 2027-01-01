// Called before vector code or interrupts on each x86 core.
#pragma once
#include <cpuid.h>
#include "simd.h"
static uint64_t xcr_read(void){
    uint32_t lo,hi;
    __asm__ volatile("xgetbv":"=a"(lo),"=d"(hi):"c"(0):"memory");
    return ((uint64_t)hi<<32)|lo;
}
static unsigned vector_enable(Simd *out){
    unsigned max=__get_cpuid_max(0,0),a,b,c,d;
    __cpuid(1,a,b,c,d);
    if((d&0x7000000)!=0x7000000)return 0; // FXSAVE, SSE and SSE2
    uintptr_t cr0,cr4;
    __asm__ volatile("mov %%cr0,%0;mov %%cr4,%1":"=r"(cr0),"=r"(cr4));
    cr0=(cr0&~12ULL)|0x22;
    cr4|=0x600;
    __asm__ volatile("mov %0,%%cr0;mov %1,%%cr4;fninit"::"r"(cr0),"r"(cr4):"memory");
    const uint32_t mxcsr=0x1f80;
    __asm__ volatile("ldmxcsr %0"::"m"(mxcsr));
    if(max<13||(c&0x14000000u)!=0x14000000u)return SIMD_SSE2;
    __cpuid_count(13,0,a,b,c,d);
    if((a&7)!=7)return SIMD_SSE2;
    unsigned states=a;
    cr4|=1u<<18;
    __asm__ volatile("mov %0,%%cr4"::"r"(cr4):"memory");
    __cpuid(1,a,b,c,d);
    if(!(c&(1u<<27)))return SIMD_SSE2;
    unsigned leaf1=c;
    uint64_t original=xcr_read(),next=original|7;
    __cpuid_count(7,0,a,b,c,d);
    if((b&bit_AVX512F)&&(states&0xe0)==0xe0)next|=0xe0;
    if(original!=next)
        __asm__ volatile("xsetbv"::"c"(0),"a"((uint32_t)next),"d"((uint32_t)(next>>32)):"memory");
    out->xcr0=xcr_read();
    return simd_mask(leaf1,b,out->xcr0);
}
