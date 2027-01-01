#ifndef LAB_ACTIVE_CLOCK_H
#define LAB_ACTIVE_CLOCK_H
#include <stdint.h>
typedef struct { uint64_t aperf,mperf; } ActiveClock;

// Both counters pause when halted. Their ratio therefore excludes sleep.
// Return zero for unavailable samples. Bound deltas before multiplying.
static uint32_t active_mhz(ActiveClock before,ActiveClock after,uint32_t ref_mhz){
    uint64_t a=after.aperf-before.aperf,m=after.mperf-before.mperf;
    if(!ref_mhz||ref_mhz>65535||!a||m<4096||
       a>UINT64_C(100000000000)||m>UINT64_C(100000000000))return 0;
    uint64_t mhz=(a*ref_mhz+m/2)/m;
    return mhz>=100&&mhz<=10000?(uint32_t)mhz:0;
}
// Package energy wraps at 32 bits. Limit elapsed time before scaling
// and report the actual sampling window alongside the average.
typedef struct {uint32_t energy,shift,mw,ms;uint64_t time;} PackagePower;
static void power_sample(PackagePower *p,uint32_t energy,uint64_t now,uint64_t rate){
    uint32_t delta=energy-p->energy;
    uint64_t elapsed=now-p->time;
    p->energy=energy;p->time=now;p->ms=p->mw=0;
    if(p->shift>24||rate<1000000||rate>UINT64_C(20000000000)||elapsed>10*rate)return;
    uint64_t ms=(elapsed*1000+rate/2)/rate;
    if(ms<10)return;
    uint64_t mw=(delta*UINT64_C(1000000))/(ms<<p->shift);
    if(mw>UINT32_MAX)return;
    p->ms=ms;p->mw=mw;
}
#endif
