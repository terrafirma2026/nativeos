// Performance policy on the OptiPlex boot processor. Intel SDM vol. 4,
// IA32_MISC_ENABLE[38] = Turbo Mode Disable. Preserve every other bit.
#ifndef LAB_TURBO_H
#define LAB_TURBO_H
#include <stdint.h>
enum TurboState { TURBO_SKIPPED, TURBO_ALREADY, TURBO_ENABLED, TURBO_MISMATCH };
static enum TurboState turbo_state;

// Request the stock single-core Turbo ratio once, as a performance governor
// would. Do not change Turbo ratios, voltage, power limits or PROCHOT.
// IA32_PERF_CTL is ignored when hardware-managed P-states are enabled.
enum PerfMode { PERF_NONE, PERF_HWP, PERF_NO_EIST, PERF_LIMIT, PERF_REQUEST };
static uint32_t perf_result;
static uint32_t request_peak(CpuId cpu,uint64_t misc){
    if((cpu_leaf(6,0).a&128) && (cpu_counter(0x770)&1))return PERF_HWP;
    if(!(cpu.c&(1u<<7)) || !(misc&(1u<<16)))return PERF_NO_EIST;
    unsigned peak=cpu_counter(0x1ad)&255;
    if(peak!=31)return PERF_LIMIT|(peak<<8);
    uint64_t prior=cpu_counter(0x199);
    uint64_t target=(prior&~(UINT64_C(0xff00)|(UINT64_C(1)<<32)))|(peak<<8);
    if(prior!=target)performance_write(0x199,target);
    uint64_t result=cpu_counter(0x199);
    return PERF_REQUEST|(unsigned)(prior&0xff00)|((unsigned)(result&0xff00)<<8)|
           ((unsigned)(target==result)<<24);
}
#include "frequency.h"
static int turbo_brand(const uint8_t brand[48]){
    static const char sku[]="i5-6500T";
    for(unsigned i=0;i+sizeof(sku)<=48;i++){
        if(i && brand[i-1]!=' ')continue;
        unsigned n=0;
        while(n<sizeof(sku)-1 && brand[i+n]==sku[n])n++;
        if(n==sizeof(sku)-1 && (!brand[i+n]||brand[i+n]==' '))return 1;
    }
    return 0;
}
static enum TurboState start_turbo(int dell_boot_volume){
    if(!dell_boot_volume)return TURBO_SKIPPED;
    CpuId vendor=cpu_leaf(0,0),cpu=cpu_leaf(1,0);
    if(!dell_skylake(vendor,cpu)||vendor.a<0x16||
       cpu_leaf(0x80000000,0).a<0x80000004||
       (cpu_leaf(0x16,0).b&65535)!=3100)return TURBO_SKIPPED;
    uint8_t brand[48];
    cpu_brand(brand);
    if(!turbo_brand(brand))return TURBO_SKIPPED;

    const uint64_t mask=UINT64_C(1)<<38;
    uint64_t original=cpu_counter(0x1a0);
    uint64_t desired=original&~mask;
    if(original!=desired)performance_write(0x1a0,desired);
    if(cpu_counter(0x1a0)!=desired || !(cpu_leaf(6,0).a&2))
        return TURBO_MISMATCH;
    perf_result=request_peak(cpu,desired);
    return original==desired?TURBO_ALREADY:TURBO_ENABLED;
}
#endif
