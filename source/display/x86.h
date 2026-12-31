#pragma once
#include <immintrin.h>
#include "../native/core/cpu/simd.h"
#include "../native/core/timers/ordered.h"
#define ISA sse2
#define LANES 4
#define ATTR __attribute__((target("sse2")))
#include "vector.inc"
#define ISA avx
#define LANES 8
#define COPY_ONLY
#define ATTR __attribute__((target("avx")))
#include "vector.inc"
#define ISA avx2
#define LANES 8
#define ATTR __attribute__((target("avx2")))
#include "vector.inc"
#define ISA avx512
#define LANES 16
#define ATTR __attribute__((target("avx512f")))
#include "vector.inc"

// All channel products and sums are exact integers below 65536. Truncate
// after division by 256 to match the integer renderer, even at alpha 255.
static __attribute__((target("avx,fma"))) void blend_fma(uint32_t *d,unsigned n,uint32_t color,unsigned a){
    __m128 k=_mm_set1_ps((256-a)/256.0f);
    __m128 r=_mm_set1_ps(((color>>16)&255)*a/256.0f);
    __m128 g=_mm_set1_ps(((color>>8)&255)*a/256.0f);
    __m128 b=_mm_set1_ps((color&255)*a/256.0f);
    __m128i mask=_mm_set1_epi32(255);
    for(unsigned i=0;i<n;i+=4){
        __m128i p=_mm_loadu_si128((const __m128i *)(d+i));
        __m128i red=_mm_cvttps_epi32(_mm_fmadd_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p,16),mask)),k,r));
        __m128i green=_mm_cvttps_epi32(_mm_fmadd_ps(_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(p,8),mask)),k,g));
        __m128i blue=_mm_cvttps_epi32(_mm_fmadd_ps(_mm_cvtepi32_ps(_mm_and_si128(p,mask)),k,b));
        _mm_storeu_si128((__m128i *)(d+i),_mm_or_si128(_mm_or_si128(_mm_slli_epi32(red,16),_mm_slli_epi32(green,8)),blue));
    }
}
static const struct {unsigned bit;PixelOps ops;} pixel_candidates[]={
#ifdef __SSE2__
    {SIMD_SSE2,{fill_sse2,blend_sse2,blit_sse2,NULL,NULL}},
#else
    {SIMD_SSE2,{fill_sse2,blend_sse2,blit_sse2,store_sse2,store_sse2}},
#endif
    {SIMD_AVX,{fill_avx,NULL,blit_avx,NULL,NULL}},
    {SIMD_AVX2,{fill_avx2,blend_avx2,NULL,store_avx2,store_avx2}},
    {SIMD_FMA,{.blend=blend_fma}},
    {SIMD_AVX512,{fill_avx512,blend_avx512,blit_avx512,store_avx512,store_avx512}}
};
