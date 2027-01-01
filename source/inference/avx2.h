#pragma once
#include <immintrin.h>

// x86-64 only. Pair safety is proven while packing. Two independent
// accumulators produce 16 outputs per broadcast. Tail reads stay in range.
__attribute__((target("avx2")))
static void infer_avx2(const uint8_t *a,const int8_t *w,int32_t *sum,unsigned n){
    __m256i lo=_mm256_load_si256((const __m256i *)sum);
    __m256i hi=_mm256_load_si256((const __m256i *)(sum+8));
    const __m256i ones=_mm256_set1_epi16(1);
    for(;n>=4;n-=4,a+=4,w+=64){
        __m256i x,y;
        __asm__(
            "vpbroadcastd %[a],%[x]\n\t"
            "vpmaddubsw %[low],%[x],%[y]\n\t"
            "vpmaddubsw %[high],%[x],%[x]\n\t"
            "vpmaddwd %[ones],%[y],%[y]\n\t"
            "vpmaddwd %[ones],%[x],%[x]\n\t"
            "vpaddd %[y],%[lo],%[lo]\n\t"
            "vpaddd %[x],%[hi],%[hi]"
            : [x]"=&x"(x),[y]"=&x"(y),[lo]"+x"(lo),[hi]"+x"(hi)
            : [a]"m"(*(const uint8_t (*)[4])a),[ones]"x"(ones),
              [low]"m"(*(const int8_t (*)[32])w),[high]"m"(*(const int8_t (*)[32])(w+32)));
    }
    _mm256_store_si256((__m256i *)sum,lo);
    _mm256_store_si256((__m256i *)(sum+8),hi);
    if(n)infer_scalar(a,w,sum,n);
}
