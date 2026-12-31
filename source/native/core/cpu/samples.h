#pragma once
#include <stdint.h>
#define JOB_BATCH 1024
enum { JOB_IDLE, JOB_PRNG, JOB_FILTER, JOB_BENCH, JOB_STOP };
typedef struct {
    uint32_t seq, ack, active, last, value, index;
    uint64_t started, elapsed, samples, worst, busy;
} Worker;
static inline uint32_t next_sample(uint32_t x){
    x^=x<<13;x^=x>>17;return x^(x<<5);
}
static inline uint32_t fir_scalar(const uint32_t *p){
    uint32_t x=0;
    for(unsigned i=0;i<JOB_BATCH;i++)
        x+=(p[i]+4*p[i+1]+6*p[i+2]+4*p[i+3]+p[i+4])>>4;
    return x;
}
