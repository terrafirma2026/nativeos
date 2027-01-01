#include <assert.h>
#include <stdio.h>
#include "core/cpu/active_clock.h"
int main(void){
    ActiveClock zero={0,0};
    // The same clock for a full second and for 0.1% of a second.
    assert(active_mhz(zero,(ActiveClock){3100000000,800000000},800)==3100);
    assert(active_mhz(zero,(ActiveClock){3100000,800000},800)==3100);
    assert(active_mhz(zero,(ActiveClock){80000,80000},800)==800);
    assert(active_mhz(zero,(ActiveClock){200000,80000},800)==2000);
    assert(active_mhz(zero,(ActiveClock){280000,80000},800)==2800);
    assert(active_mhz(zero,(ActiveClock){309960,80000},800)==3100);
    assert(!active_mhz(zero,zero,800));
    assert(!active_mhz(zero,(ActiveClock){50,10},800));
    assert(!active_mhz(zero,(ActiveClock){UINT64_MAX,8000},800));
    assert(active_mhz((ActiveClock){UINT64_MAX-9999,UINT64_MAX-4999},
                       (ActiveClock){21000,3000},800)==3100);
    PackagePower p={.energy=UINT32_MAX-16383,.shift=14};
    power_sample(&p,0,1000000,1000000);
    assert(p.mw==1000&&p.ms==1000);
    power_sample(&p,8192,1250000,1000000);
    assert(p.mw==2000&&p.ms==250);
    power_sample(&p,8192,1250001,1000000);assert(!p.ms&&!p.mw);
    power_sample(&p,9999,25000000,1000000);assert(!p.ms);
    p.shift=25;power_sample(&p,10000,26000000,1000000);assert(!p.ms);
    puts("PASS package power across timer windows, energy wrap and invalid samples");
    puts("PASS active clock across idle, speed changes, invalid samples and counter wrap");
}
