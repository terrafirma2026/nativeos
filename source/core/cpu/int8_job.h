#include "int8_avx2.h"
#include "registers.h"
// Prepare and check one bounded piece per worker turn, outside timed windows.
static void i8_prepare(I8Run *s){
    I8Matrix *m=(I8Matrix *)s->data;
    if(!s->ready){
        unsigned size=s->mode==I8_SOAK?65536:I8_BYTES;
        int8_t *p=s->data+s->offset;
        unsigned rng=s->seed;
        for(unsigned i=0;i<I8_BATCH*2;i+=4){
            rng=next_sample(rng);
            __builtin_memcpy(p+i,&rng,4);
        }
        s->seed=rng;
        if(!s->offset){
            p[0]=p[1]=p[16]=p[17]=-128;
            s->errors+=i8_reg(p)!=i8_ref(p,p+16,16,1)*(I8_REG_MACS/16);
        }
        s->errors+=i8_dot(p)!=i8_ref(p,p+I8_BATCH,I8_BATCH,1);
        s->offset+=I8_BATCH*2;
        if(s->offset==size){s->offset=0;s->ready=1;}
    }else{
        unsigned rows=s->ready==1?4:6;
        if(s->ready==1&&!s->offset)i8_pack(m);
        s->errors+=i8_verify(m,s->offset,rows);
        s->offset+=rows;
        if(s->offset==I8_M){s->offset=0;s->ready++;}
    }
}
static inline uint64_t i8_cycles(I8Run *s){
    return s->msr?cpu_counter(0xe8):0;
}
static int i8_step(I8Run *s){
    if(s->mode==I8_POST)return 0;
    if(s->ready<3){i8_prepare(s);return !s->errors;}
    uint64_t target=s->start+s->phase*s->hz;
    uint64_t now=ordered_time();
    if(tick_before(now,target))return 1;
    unsigned test=s->mode==I8_SOAK?I8_TILE6:s->phase;
    I8Sample *v=&s->result[s->phase];
    I8Matrix *m=(I8Matrix *)s->data;
    unsigned rows=test==I8_TILE4?4:6;
    if(!v->begin){
        if(now-target>s->hz/10){s->errors++;return 0;}
        v->begin=ordered_time();
        v->cycles=i8_cycles(s);
    }
    if(test==I8_REG){
        s->signature+=(uint32_t)i8_reg(s->data);
        v->macs+=I8_REG_MACS;
    }else if(test<=I8_RAM){
        static const unsigned sizes[]={0,16384,131072,1048576,I8_BYTES};
        for(unsigned n=0;n<4;n++){
            __asm__ volatile("":::"memory");
            s->signature+=(uint32_t)i8_dot(s->data+s->offset);
            s->offset=(s->offset+I8_BATCH*2)&(sizes[test]-1);
        }
        v->macs+=4*I8_BATCH;
    }else{
        if(test==I8_FULL&&!s->offset)i8_pack(m);
        i8_tile(m,s->offset,rows);
        s->offset+=rows;
        if(s->offset!=I8_M)return 1;
        s->offset=0;
        s->signature+=(uint32_t)m->c[0][0];
        v->macs+=I8_M*I8_N*I8_K;
    }
    if(tick_before(ordered_time(),target+s->hz))return 1;
    v->cycles=i8_cycles(s)-v->cycles;
    v->end=ordered_time();
    if(s->msr)v->thermal=cpu_counter(0x19c);
    s->offset=0;
    return ++s->phase<(s->mode==I8_SOAK?I8_SECONDS:I8_PHASES);
}
