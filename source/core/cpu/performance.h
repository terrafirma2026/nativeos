// Portable requests are percentages of the local highest performance level.
// Intel SDM Vol. 4, IA32_HWP_* and AMD64 APM Vol. 2, CPPC MSRs.
// Discovery is read-only. Enable the advertised interface only on a request.
#ifndef NATIVE_CPU_PERFORMANCE_H
#define NATIVE_CPU_PERFORMANCE_H
#include "target.h"
static unsigned performance_kind(void){
    CpuId vendor=cpu_leaf(0,0),cpu=cpu_leaf(1,0);
    if(!(cpu.d&32)||(cpu.c&(1u<<31)))return 0;
    if(vendor.b==0x756e6547&&vendor.d==0x49656e69&&vendor.c==0x6c65746e)
        return vendor.a>=6&&(cpu_leaf(6,0).a&128)?PERF_INTEL:0;
    if(vendor.b==0x68747541&&vendor.d==0x69746e65&&vendor.c==0x444d4163&&
       cpu_leaf(0x80000000,0).a>=0x80000008&&(cpu_leaf(0x80000008,0).b&(1u<<27)))
        return PERF_AMD;
    return 0;
}
static int performance_level(int amd,unsigned level){
    uint32_t request=amd?0xc00102b3u:0x774;
    // Set min, max and desired together. Keep EPP and activity window.
    // Intel bit 42 selects a package request instead of this logical CPU.
    uint64_t mask=0xffffffULL|(amd?0:1ULL<<42);
    uint64_t old=cpu_counter(request);
    uint64_t desired=(old&~mask)|level*0x10101u;
    if(desired!=old)performance_write(request,desired);
    return !((cpu_counter(request)^desired)&mask);
}
static unsigned performance_request(unsigned kind,unsigned percent){
    if(!percent||percent>100||!kind||performance_kind()!=kind)return 0;
    int amd=kind==PERF_AMD;
    uint32_t enable=amd?0xc00102b1u:0x770;
    if(!(cpu_counter(enable)&1)){
        performance_write(enable,1);
        if(!(cpu_counter(enable)&1))return 0;
    }
    uint32_t caps=cpu_counter(amd?0xc00102b0u:0x771);
    unsigned low=amd?caps&255:caps>>24,high=amd?caps>>24:caps&255;
    if(!low||high<low)return 0;
    unsigned level=(percent*high+50)/100;
    if(level<low)level=low;
    return performance_level(amd,level)?percent:0;
}
#endif
