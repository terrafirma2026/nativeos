#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "core/cpu/fir.h"
#include "core/memory/copy.h"
static void check_mask(void){
    unsigned cpuid=0x1c001000;
    assert(simd_mask(cpuid,32,7)==15);
    assert(simd_mask(cpuid,65568,231)==31);
    for(unsigned i=5;i<=7;i++)assert(simd_mask(cpuid,65568,231^(1u<<i))==15);
    assert(simd_mask(cpuid,0,7)==11);
    assert(simd_mask(cpuid^4096,32,7)==7);
    assert(simd_mask(cpuid^4096,0,7)==3);
    for(unsigned i=0;i<3;i++){
        assert(simd_mask(cpuid^(1u<<(26+i)),32,7)==1);
        assert(simd_mask(cpuid,32,7^(1u<<i))==1);
    }
}
int main(void){
    check_mask();
    uint32_t p[JOB_BATCH+12],x=23;
    int avx=__builtin_cpu_supports("avx"),avx2=__builtin_cpu_supports("avx2");
    int fma=avx&&__builtin_cpu_supports("fma");
    for(unsigned j=0;j<256;j++){
        for(unsigned i=0;i<JOB_BATCH+12;i++){
            x=1664525*x+1013904223;
            p[i]=j==0?0:j==1?65535:x>>16;
        }
        uint32_t *q=p+(j%8);
        uint32_t reference=fir_scalar(q);
        assert(fir_sse2(q)==reference);
        if(avx2)assert(fir_avx2(q)==reference);
        if(fma)assert(fir_fma(q)==reference);
    }
    if(avx){
        for(unsigned n=96;n<=384;n++){
            unsigned char *a=malloc(n),*b=malloc(n);
            assert(a&&b);
            memset(a,47,n);
            copy_avx(b,a,n);
            assert(!memcmp(a,b,n));
            free(a);free(b);
        }
        unsigned char dst[4352],src[4352];
        for(unsigned i=0;i<sizeof(src);i++)src[i]=(i*17+i/13)&255;
        for(unsigned n=0;n<=4096;n++){
            unsigned d=n%64+1,s=(n*7)%64;
            memset(dst,0xaa,sizeof(dst));
            assert(copy_avx(dst+d,src+s,n)==dst+d);
            assert(!memcmp(dst+d,src+s,n)&&dst[d-1]==0xaa&&dst[d+n]==0xaa);
        }
    }
    printf("PASS feature masks, FIR reference and copy tails (AVX %d AVX2 %d FMA %d)\n",!!avx,!!avx2,!!fma);
}
