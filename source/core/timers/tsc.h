static UINT64 ticks(void){
    UINT32 lo,hi;__asm__ volatile("rdtsc":"=a"(lo),"=d"(hi));
    return ((UINT64)hi<<32)|lo;
}
static UINT64 hz;
#include "duration.h"
static UINT64 network_epoch;
static ClockScale ms_scale;
static inline void start_network_clock(void){
    ms_scale=clock_scale(hz/1000);
    network_epoch=ticks();
}
UINT64 lab_time(void){return clock_units(ms_scale,ticks()-network_epoch);}
