// Exact signed byte products. Widen first so even -128 * -128 pairs
// accumulate without the saturation of VPMADDUBSW.
#pragma once
#include <immintrin.h>
#include "int8.h"
#pragma GCC push_options
#pragma GCC target("avx2")
static inline __m256i i8_expand(const int8_t *p){
    return _mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)p));
}
static inline int32_t i8_reduce(__m256i x){
    __m128i a=_mm_add_epi32(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
    a=_mm_add_epi32(a,_mm_srli_si128(a,8));
    return _mm_cvtsi128_si32(_mm_add_epi32(a,_mm_srli_si128(a,4)));
}
// 8 independent accumulators, 64 vectors of 16 products per turn. Keep
// invariant multiplication inside the timed loop even under -O3.
#define I8_MAC(t,a) "vpmaddwd %[x],%[y],%%ymm" #t "\n\t" \
                    "vpaddd %%ymm" #t ",%%ymm" #a ",%%ymm" #a "\n\t"
enum { I8_REG_MACS=64*64*16 };
static __attribute__((noinline)) int32_t i8_reg(const int8_t *p){
    __m256i acc;
    unsigned turns=64;
    __asm__ volatile(
        ".irp a,0,1,2,3,4,5,6,7\n\t"
        "vpxor %%ymm\\a,%%ymm\\a,%%ymm\\a\n\t.endr\n\t"
        ".p2align 5\n1:\n\t.rept 8\n\t"
        I8_MAC(8,0) I8_MAC(9,1) I8_MAC(10,2) I8_MAC(11,3)
        I8_MAC(8,4) I8_MAC(9,5) I8_MAC(10,6) I8_MAC(11,7)
        ".endr\n\tdec %[n]\n\tjnz 1b\n\t"
        "vpaddd %%ymm4,%%ymm0,%%ymm0\n\tvpaddd %%ymm5,%%ymm1,%%ymm1\n\t"
        "vpaddd %%ymm6,%%ymm2,%%ymm2\n\tvpaddd %%ymm7,%%ymm3,%%ymm3\n\t"
        "vpaddd %%ymm2,%%ymm0,%%ymm0\n\tvpaddd %%ymm3,%%ymm1,%%ymm1\n\t"
        "vpaddd %%ymm1,%%ymm0,%[sum]"
        : [sum]"=x"(acc),[n]"+r"(turns)
        : [x]"x"(i8_expand(p)),[y]"x"(i8_expand(p+16))
        : "cc","ymm0","ymm1","ymm2","ymm3","ymm4","ymm5","ymm6","ymm7",
          "ymm8","ymm9","ymm10","ymm11");
    return i8_reduce(acc);
}
#undef I8_MAC
static __attribute__((noinline)) int32_t i8_dot(const int8_t *p){
    __m256i s=_mm256_setzero_si256();
    #pragma GCC unroll 8
    for(unsigned i=0;i<I8_BATCH;i+=16)
        s=_mm256_add_epi32(s,_mm256_madd_epi16(i8_expand(p+i),i8_expand(p+i+I8_BATCH)));
    return i8_reduce(s);
}
// Interleave two A rows at a time and 16 B columns at a time. A single
// prepacked panel serves both tile sizes. Each broadcast covers two K values.
static void i8_pack(I8Matrix *m){
    int16_t *a=m->x,*b=m->y;
    for(unsigned r=0;r<I8_M;r+=2)
        for(unsigned k=0;k<I8_K;k+=16){
            __m128i x=_mm_load_si128((const __m128i *)&m->a[r][k]);
            __m128i y=_mm_load_si128((const __m128i *)&m->a[r+1][k]);
            _mm256_store_si256((__m256i *)a,_mm256_cvtepi8_epi16(_mm_unpacklo_epi16(x,y)));
            _mm256_store_si256((__m256i *)(a+16),_mm256_cvtepi8_epi16(_mm_unpackhi_epi16(x,y)));
            a+=32;
        }
    for(unsigned j=0;j<I8_N;j+=16)
        for(unsigned k=0;k<I8_K;k+=2){
            __m128i x=_mm_load_si128((const __m128i *)&m->b[k][j]);
            __m128i y=_mm_load_si128((const __m128i *)&m->b[k+1][j]);
            _mm256_store_si256((__m256i *)b,_mm256_cvtepi8_epi16(_mm_unpacklo_epi8(x,y)));
            _mm256_store_si256((__m256i *)(b+16),_mm256_cvtepi8_epi16(_mm_unpackhi_epi8(x,y)));
            b+=32;
        }
}
// Reserve two vector accumulators per row and reuse both weight vectors.
// Explicit register constraints keep GCC from spilling the inner loop.
#define I8_ROW(i) do { \
    __m256i v,t; \
    __asm__ volatile( \
        "vpbroadcastd %[pair],%[v]\n\t" \
        "vpmaddwd %[l],%[v],%[t]\n\t" \
        "vpmaddwd %[h],%[v],%[v]\n\t" \
        "vpaddd %[t],%[x],%[x]\n\t" \
        "vpaddd %[v],%[y],%[y]" \
        : [v]"=&x"(v),[t]"=&x"(t),[x]"+x"(x##i),[y]"+x"(y##i) \
        : [l]"x"(l),[h]"x"(h),[pair]"m"(*(const int16_t (*)[2])(a+2*((i)&1)+2*I8_K*((i)/2)))); \
} while(0)
#define I8_STORE(i) do { \
    _mm256_store_si256((__m256i *)&m->c[row+i][j],x##i); \
    _mm256_store_si256((__m256i *)&m->c[row+i][j+8],y##i); \
} while(0)
static inline __attribute__((always_inline)) void i8_rows(I8Matrix *m,unsigned row,unsigned rows){
    for(unsigned j=0;j<I8_N;j+=16){
        __m256i z=_mm256_setzero_si256();
        __m256i x0=z,x1=z,x2=z,x3=z,x4=z,x5=z,y0=z,y1=z,y2=z,y3=z,y4=z,y5=z;
        const int16_t *a=m->x+row*I8_K,*b=m->y+j*I8_K;
        #pragma GCC unroll 2
        for(unsigned k=0;k<I8_K;k+=2,a+=4,b+=32){
            __m256i l=_mm256_load_si256((const __m256i *)b);
            __m256i h=_mm256_load_si256((const __m256i *)(b+16));
            I8_ROW(0);I8_ROW(1);I8_ROW(2);I8_ROW(3);
            if(rows==6){I8_ROW(4);I8_ROW(5);}
        }
        I8_STORE(0);I8_STORE(1);I8_STORE(2);I8_STORE(3);
        if(rows==6){I8_STORE(4);I8_STORE(5);}
    }
}
#undef I8_ROW
#undef I8_STORE
static __attribute__((noinline)) void i8_tile(I8Matrix *m,unsigned row,unsigned rows){
    if(rows==4)i8_rows(m,row,4);
    else i8_rows(m,row,6);
}
#pragma GCC pop_options
// Reference is intentionally scalar, independent of both packing layouts.
static __attribute__((optimize("no-tree-vectorize"))) int32_t i8_ref(const int8_t *a,const int8_t *b,unsigned n,unsigned stride){
    int32_t sum=0;
    for(unsigned k=0;k<n;k++)sum+=(int32_t)a[k]*b[k*stride];
    return sum;
}
static unsigned i8_verify(I8Matrix *m,unsigned row,unsigned rows){
    i8_tile(m,row,rows);
    for(unsigned i=row;i<row+rows;i++)
        for(unsigned j=0;j<I8_N;j++)
            if(m->c[i][j]!=i8_ref(m->a[i],(const int8_t *)m->b+j,I8_K,I8_N))return 1;
    return 0;
}
