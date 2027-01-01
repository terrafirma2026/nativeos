// Run locally on each processor after firmware handoff. All IRQ handlers
// use integer registers only. There are no tasks with shared vector state.
#include "vector.h"
#include "fir.h"
#include "../memory/copy.h"
#include "../timers/ordered.h"
static __attribute__((target("avx512f"),noinline)) int probe512(const uint32_t *src){
    __m512i data=_mm512_loadu_si512(src);
    __m512i plus=_mm512_add_epi32(data,_mm512_set1_epi32(1));
    __asm__ volatile("":"+v"(plus));
    return _mm512_cmpeq_epi32_mask(_mm512_sub_epi32(plus,_mm512_set1_epi32(1)),data)==0xffff;
}
void simd_setup(Simd *out){
    out->bits=sizeof(void *)*8;
    out->enabled=vector_enable(out);
    uint32_t input[JOB_BATCH+4] __attribute__((aligned(32)));
    for(unsigned i=0;i<JOB_BATCH+4;i++)input[i]=((i*7321u)^(i*133u+171u))&65535;
    unsigned allowed=out->enabled;
    if(allowed&SIMD_AVX){
        uint32_t dst[65];
        copy_avx(dst,input,sizeof(dst));
        for(unsigned i=0;i<32;i++)if(input[i]!=dst[i])allowed=SIMD_SSE2;
        out->verified=allowed&SIMD_AVX;
    }
    if((allowed&SIMD_AVX512)&&probe512(input))out->verified|=SIMD_AVX512;
    const unsigned flags[FIR_PATHS]={SIMD_SSE2,SIMD_AVX2,SIMD_FMA};
    uint32_t reference=fir_scalar(input);
    uint64_t times[FIR_PATHS][5];
    for(unsigned trial=0;trial<5;trial++)for(unsigned j=0;j<FIR_PATHS;j++){
        unsigned k=(j+trial)%FIR_PATHS,flag=flags[k];
        if(!(allowed&flag))continue;
        uint32_t result=0;
        uint64_t start=ordered_time();
        for(unsigned i=0;i<8;i++){
            __asm__ volatile("":::"memory");
            result+=fir_run(k,input);
        }
        uint64_t delta=ordered_time()-start;
        if(result!=reference*8||!delta){allowed&=~flag;continue;}
        unsigned i=trial;
        while(i&&times[k][i-1]>delta){times[k][i]=times[k][i-1];i--;}
        times[k][i]=delta;
    }
    uint64_t best=UINT64_MAX;
    for(unsigned k=0;k<FIR_PATHS;k++)if(allowed&flags[k]){
        out->verified|=flags[k];
        out->cycles[k]=times[k][2];
        if(out->cycles[k]<best){best=out->cycles[k];out->selected=k;}
    }
}
