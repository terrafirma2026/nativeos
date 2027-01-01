#include "int8_unsigned.h"
#include "registers.h"
// The two kernels see identical values after applying the U8 zero point.
// Quantise the generated fixture once, before measuring either layout.
static int i8_pair_prepare(I8Pair *m){
    for(unsigned k=0;k<I8_K;k++)
        for(unsigned j=0;j<I8_N;j++)
            m->s.b[k][j]=(((128+m->s.b[k][j])*129)>>8)-64;
    if(!u8_weights(&m->s))return 1;
    int8_t *a=m->s.a[0];
    for(unsigned i=0;i<16;i++)a[i+16]=m->s.b[0][i];
    for(unsigned i=0;i<I8_M;i++)
        for(unsigned k=0;k<I8_K;k++)m->a[i][k]=128+m->s.a[i][k];
    int32_t sum=0;
    for(unsigned i=0;i<16;i++)sum+=m->a[0][i]*a[16+i];
    if(u8_reg(m->a[0],a+16)!=sum*(U8_REG_MACS/16)||
       i8_reg(a)!=i8_ref(a,a+16,16,1)*(I8_REG_MACS/16))return 1;
    u8_pack(m);
    return 0;
}
// Prepare and check one bounded piece per worker turn, outside timed windows.
static void i8_prepare(I8Run *s){
    I8Matrix *m=(I8Matrix *)s->data;
    if(!s->ready){
        unsigned size=s->mode==I8_RUN?I8_BYTES:65536;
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
        static const unsigned heights[]={0,4,6,4,5};
        unsigned rows=heights[s->ready];
        if(s->ready==1&&!s->offset){
            if(s->mode>=I8_COMPARE&&i8_pair_prepare((I8Pair *)m)){s->errors++;return;}
            i8_pack(m);
        }
        if(s->ready<3)s->errors+=i8_verify(m,s->offset,rows);
        else s->errors+=u8_verify((I8Pair *)m,s->offset,rows);
        s->offset+=rows;
        if(s->offset==I8_M){s->offset=0;s->ready++;}
    }
}
static inline uint64_t i8_cycles(I8Run *s){
    return s->msr?cpu_counter(0xe8):0;
}
static int i8_step(I8Run *s){
    if(s->mode==I8_POST)return 0;
    int paired=s->mode>=I8_COMPARE;
    if(s->ready<(paired?5u:3u)){i8_prepare(s);return !s->errors;}
    uint64_t target=s->start+s->phase*s->hz;
    uint64_t now=ordered_time();
    if(tick_before(now,target))return 1;
    unsigned test=s->phase;
    if(s->mode==I8_COMPARE)test=i8_compare[s->phase];
    else if(s->mode==I8_SOAK||s->mode==I8_S8_LONG)test=I8_TILE6;
    else if(s->mode==I8_U8_LONG)test=U8_TILE5;
    I8Sample *v=&s->result[s->phase];
    I8Matrix *m=(I8Matrix *)s->data;
    if(!v->begin){
        if(now-target>s->hz/10){s->errors++;return 0;}
        v->begin=ordered_time();
        v->cycles=i8_cycles(s);
    }
    if(test==U8_REG){
        s->signature+=(uint32_t)u8_reg(((I8Pair *)m)->a[0],m->a[0]+16);
        v->macs+=U8_REG_MACS;
    }else if(test==I8_REG){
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
        unsigned rows=test==I8_TILE4||test==U8_TILE4?4:test>=U8_TILE5?5:6;
        if(test>=U8_TILE4){
            if(test==U8_FULL&&!s->offset)u8_pack((I8Pair *)m);
            u8_tile((I8Pair *)m,s->offset,rows);
        }else{
            if(test==I8_FULL&&!s->offset)i8_pack(m);
            i8_tile(m,s->offset,rows);
        }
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
    return ++s->phase<i8_windows(s->mode);
}
