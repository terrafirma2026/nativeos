// Force each available ISA, including candidates that lost boot selection.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define DISPLAY_SIMD 1
#define PANEL_TEST
#include "../../display/span.h"
#ifdef __aarch64__
#include "../../display/neon.c"
#endif
static void unexpected_compare(uint32_t *d,const uint32_t *s,const uint32_t *old,unsigned n){
    (void)d;(void)s;(void)old;(void)n;
    assert(0&&"unchanged shared pixels must skip the comparison");
}
static void exercise(PixelOps ops){
    enum { N=288 };
    _Alignas(64) uint32_t a[N],b[N],s[N],old[N];
    Display out={a,N,1,N,0};
    for(unsigned i=0;i<N;i++)s[i]=0xfabd723u*i;
    pixel_ops.compare=unexpected_compare;
    display_write(&out,0,0,s,s,256);
    pixel_ops=ops;
    for(unsigned x=1;x<=16;x++)for(unsigned n=0;n<=256;n++){
        uint32_t c=0x97ac11u*n;
        memcpy(a,s,sizeof a);memcpy(b,s,sizeof b);
        pixel_fill(a+x,n,c);for(unsigned i=0;i<n;i++)b[x+i]=c;
        assert(!memcmp(a,b,sizeof a));
        pixel_copy(a+x,s+3,n);memcpy(b+x,s+3,n*sizeof(*s));
        assert(!memcmp(a,b,sizeof a));
        for(unsigned i=0;i<n;i++)b[x+i]=tint(b[x+i],c,n);
        pixel_blend(a+x,n,c,n);
        assert(!memcmp(a,b,sizeof a));
        for(unsigned mode=0;mode<4;mode++){
            memset(a,0x5a,sizeof a);memset(b,0x5a,sizeof b);
            unsigned changed=0;
            for(unsigned i=0;i<n;i++){
                old[i]=s[i+1]^(mode==2||(mode==3&&i%7==0));
                if(!mode||old[i]!=s[i+1]){changed++;b[x+i]=s[i+1];}
            }
            writes=0;
            display_write(&out,x,0,s+1,mode?old:NULL,n);
            display_finish();
            assert(writes==changed&&!memcmp(a,b,sizeof a));
        }
    }
}
int main(void){
    pixel_select(0);
    exercise(pixel_ops);
#ifdef __aarch64__
    exercise(neon_pixels);
    pixel_select(1);
#else
    unsigned mask=SIMD_SSE2;
    if(__builtin_cpu_supports("avx"))mask|=SIMD_AVX;
    if(__builtin_cpu_supports("avx2"))mask|=SIMD_AVX2;
    if(__builtin_cpu_supports("fma"))mask|=SIMD_FMA;
    if(__builtin_cpu_supports("avx512f"))mask|=SIMD_AVX512;
    for(unsigned i=0;i<sizeof(pixel_candidates)/sizeof(*pixel_candidates);i++)
        if(mask&pixel_candidates[i].bit)exercise(pixel_candidates[i].ops);
    pixel_select(mask);
    printf("Tested x86 pixel feature mask %u\n",mask);
#endif
    exercise(pixel_ops);
    puts("PASS graphics dispatch, unaligned rows, tails, blending and exact writes");
}
