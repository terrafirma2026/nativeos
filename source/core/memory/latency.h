// A single random cycle, one pointer per cache line. All links stay in
// temporary allocator-owned memory. No user-supplied addresses or lengths.
#ifndef LAB_LATENCY_H
#define LAB_LATENCY_H
#include "lines.h"
typedef struct LatencyLine {
    struct LatencyLine *next;
    uint8_t pad[CACHE_LINE-sizeof(void *)];
} LatencyLine;
_Static_assert(sizeof(LatencyLine)==CACHE_LINE,"one pointer per line");
enum { LATENCY_BATCHES=8,LATENCY_MAX_KIB=32768 };
typedef struct { uint64_t low,median,high; unsigned loads; } LoadTimes;

// The VM and native image install a callback at runtime. Standalone
// allocator tests can use the same computation without any device state.
static void (*bench_turn)(void);
static inline void bench_yield(void){if(bench_turn)bench_turn();}
enum { WALK_SLICE=2048 };
// Sattolo shuffle of the identity permutation. Each new line splices
// into the existing cycle, so the walk visits every line once per lap.
static void latency_link(LatencyLine *p,unsigned lines,uint32_t seed){
    p[0].next=p;
    for(unsigned i=1;i<lines;i++){
        if(!(i%WALK_SLICE))bench_yield();
        seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
        unsigned j=((uint64_t)seed*i)>>32;
        p[i].next=p[j].next;
        p[j].next=&p[i];
    }
}
// Positive multiples of 32 only. One data dependency, no index arithmetic
// or independent loads that could overlap in the timing window.
static inline LatencyLine *latency_walk(LatencyLine *p,unsigned loads){
    for(unsigned i=0;i<loads;i+=32)
        __asm__ volatile(".rept 32\n\tmov (%0),%0\n\t.endr":"+r"(p)::"memory");
    return p;
}
static uint64_t latency_ps(uint64_t elapsed,unsigned loads,uint64_t rate){
    uint64_t denominator=(rate*loads)/1000;
    return (elapsed*1000000000ULL+denominator/2)/denominator;
}
// Warm a full lap, then time consecutive batches. For the largest set,
// eight batches together cover the full 32 MiB. Each result is a mean
// per dependent load, never the latency of an individual memory access.
static int latency_sample(LatencyLine *base,unsigned kib,uint32_t seed,LoadTimes *result){
    if(kib<16||kib>LATENCY_MAX_KIB||(kib&(kib-1))||!hz)return 0;
    unsigned lines=kib*(1024/CACHE_LINE);
    unsigned loads=lines/LATENCY_BATCHES;
    if(loads<16384)loads=16384;
    latency_link(base,lines,seed|1u);
    fence();
    LatencyLine *p=base;
    for(unsigned n=0;n<lines;n+=WALK_SLICE){
        p=latency_walk(p,lines-n<WALK_SLICE?lines-n:WALK_SLICE);
        bench_yield();
    }
    if(p!=base)return 0;
    uint64_t samples[LATENCY_BATCHES];
    for(unsigned i=0;i<LATENCY_BATCHES;i++){
        uint64_t elapsed=0;
        for(unsigned n=0;n<loads;n+=WALK_SLICE){
            uint64_t begin=ordered_time();
            p=latency_walk(p,WALK_SLICE);
            elapsed+=ordered_time()-begin;
            bench_yield();
        }
        if(!elapsed||elapsed>hz/2)return 0;
        uint64_t ps=latency_ps(elapsed,loads,hz);
        unsigned j=i;
        while(j&&samples[j-1]>ps){samples[j]=samples[j-1];j--;}
        samples[j]=ps;
    }
    if(p!=base)return 0;
    *result=(LoadTimes){samples[0],(samples[3]+samples[4]+1)/2,samples[7],loads};
    return 1;
}
#endif
