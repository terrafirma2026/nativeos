#pragma once
#include <stdint.h>
#define JOB_BATCH 1024
enum { JOB_IDLE, JOB_PRNG, JOB_FILTER, JOB_BENCH, JOB_STOP };
#ifdef NATIVE_INT8
enum { JOB_INT8=JOB_STOP+1 };
#endif
static inline uint32_t next_sample(uint32_t x){
    x^=x<<13;x^=x>>17;return x^(x<<5);
}
static inline uint32_t sample_batch(uint32_t x){
    for(unsigned i=0;i<JOB_BATCH;i++)x=next_sample(x);
    return x;
}
static inline void fir_inputs(uint32_t *p,uint32_t index){
    for(unsigned i=0;i<JOB_BATCH;i++)p[i+4]=(index+257*(i+1))&65535;
}
static inline uint32_t fir_scalar(const uint32_t *p){
    uint32_t x=0;
    for(unsigned i=0;i<JOB_BATCH;i++)
        x+=(p[i]+4*p[i+1]+6*p[i+2]+4*p[i+3]+p[i+4])>>4;
    return x;
}
