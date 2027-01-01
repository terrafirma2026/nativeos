#ifndef NATIVE_CPU_TARGET_H
#define NATIVE_CPU_TARGET_H
#include <stdint.h>
#include "../../platform/profile.h"
enum { PERF_INTEL=4, PERF_AMD=5 };
static inline int frequency_mhz(unsigned value){
    return value>=PLATFORM_FREQ_MIN&&value<=PLATFORM_FREQ_MAX&&value%PLATFORM_FREQ_STEP==0;
}
static inline const char *frequency_unit(unsigned limit){return limit==100?"%":" MHz";}
// Parse the same bounded argument in the desktop and SSH consoles. Native
// performance levels are relative. Only the calibrated profile takes MHz.
static inline unsigned frequency_parse(const char *s,unsigned n,unsigned limit){
    if(!limit||!n||n>4)return UINT32_MAX;
    if(n==3&&s[0]=='m'&&s[1]=='a'&&s[2]=='x')return limit;
    int percent=s[n-1]=='%';
    unsigned value=0;
    for(unsigned i=0;i<n-percent;i++){
        if(s[i]<'0'||s[i]>'9')return UINT32_MAX;
        value=value*10+s[i]-'0';
    }
    if(percent){
        if(!value||value>100)return UINT32_MAX;
        if(limit==100)return value;
        value=(value*limit+50*PLATFORM_FREQ_STEP)/(100*PLATFORM_FREQ_STEP)*PLATFORM_FREQ_STEP;
        if(value<PLATFORM_FREQ_MIN)value=PLATFORM_FREQ_MIN;
    }
    return value<=limit&&frequency_mhz(value)?value:UINT32_MAX;
}
#endif
