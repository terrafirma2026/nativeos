// Shared CPU control. One producer posts a single request to the online
// workers and applies it on CPU 0. Every CPU verifies its own register.
#ifndef NATIVE_CPU_FREQUENCY_H
#define NATIVE_CPU_FREQUENCY_H
#include "target.h"
#include "performance.h"
enum { SPEED_NONE, SPEED_LEGACY, SPEED_HWP, SPEED_MOCK };
static uint32_t speed_caps;
static unsigned performance_mode,percent_target;
static int speed_allowed(void){
    return (turbo_state==TURBO_ENABLED||turbo_state==TURBO_ALREADY)&&
           (perf_result&255)==PERF_REQUEST&&(perf_result>>24);
}
static int apply_frequency(uint32_t target,uint32_t *state);
static unsigned speed_request(unsigned mode,unsigned level,int worker){
    if(mode==PERF_AMD||mode==PERF_INTEL)return performance_request(mode,level);
    if(level<8||level>31)return 0;
    if(mode==SPEED_MOCK&&worker)return level;
    if(mode==SPEED_HWP)return performance_level(0,level)?level:0;
    if(mode!=SPEED_LEGACY)return 0;
    uint64_t mask=UINT64_C(0x10000ff00),old=cpu_counter(0x199);
    uint64_t desired=(old&~mask)|(level<<8);
    if(level==8)desired|=UINT64_C(1)<<32;
    if(worker||old!=desired)performance_write(0x199,desired);
    return ((cpu_counter(0x199)^desired)&mask)?0:level;
}
#ifdef LAB_SPEED_TEST
static int speed_post(unsigned level){return level>0&&level<=100;}
static unsigned speed_confirmed(unsigned level){return speed_post(level)?4:0;}
#else
#include "speed.h"
// Each AP identifies its own backend. A shared control is offered only
// when every discovered CPU is online and speaks the same protocol.
static unsigned frequency_limit(void){
    if(performance_mode)return 100;
    return speed_allowed()&&workers_online&&workers_complete()?PLATFORM_FREQ_MAX:0;
}
static void performance_init(void){
    if(speed_allowed())return;
    unsigned kind=performance_kind();
    if(!kind||!workers_complete())return;
    for(unsigned i=0;i<worker_count;i++)
        if(speed_pages[i][AP_POLICY/4]!=kind)return;
    for(unsigned i=0;i<worker_count;i++)speed_pages[i][AP_SPEED_MODE/4]=kind;
    performance_mode=kind;
}
#endif
// Portable backends use 1..100 percent. A calibrated Dell uses MHz.
// A read leaves the hardware untouched and returns the last requested target.
static int apply_frequency(uint32_t target,uint32_t *state){
    unsigned mode=performance_mode,level=target;
    uint32_t bins=0;
    if(mode){
        if(target>100)return 0;
    }else{
        if(!speed_allowed()||(target&&!frequency_mhz(target)))return 0;
        bins=cpu_counter(0x1ad);
        if((bins&255)!=31)return 0;
        level=target/100;
        mode=speed_caps?SPEED_HWP:SPEED_LEGACY;
        if(speed_caps){
            unsigned min=speed_caps>>24;
            if((speed_caps&255)<31||min>31)return 0;
            if(level&&level<min)level=min;
        }
    }
    if(target){
        if(!speed_post(level))return 0;
        unsigned actual=speed_request(mode,level,0);
        if(performance_mode)percent_target=actual;
        if(actual!=level)return 0;
    }else level=performance_mode?percent_target:(cpu_counter(speed_caps?0x774:0x199)>>8)&255;
    state[0]=performance_mode?level:level*100;
    state[1]=bins;
    state[2]=level?speed_confirmed(level):0;
    state[3]=performance_mode?performance_mode:speed_caps;
    return 1;
}
int lab_frequency(uint32_t target,uint32_t *state){
    if(!apply_frequency(target,state))return 0;
#ifndef LAB_SPEED_TEST
    if(target&&!performance_mode)save_frequency(state[0]);
#endif
    return 1;
}
#endif
