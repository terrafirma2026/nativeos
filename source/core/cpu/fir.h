// Five-tap FIR on a 16-bit sawtooth. Each path consumes four preceding
// samples followed by JOB_BATCH new inputs. One checksum per bounded job.
#ifndef LAB_FIR_H
#define LAB_FIR_H
#include <immintrin.h>
#include "worker.h"
#include "simd.h"
_Static_assert(JOB_BATCH%8==0 && JOB_BATCH<=1024,"exact float lane accumulators");

static inline uint32_t fir_sum(__m128i x){
    x=_mm_add_epi32(x,_mm_srli_si128(x,8));
    return _mm_cvtsi128_si32(_mm_add_epi32(x,_mm_srli_si128(x,4)));
}
static __attribute__((noinline)) uint32_t fir_sse2(const uint32_t *p){
    __m128i sum=_mm_setzero_si128();
    for(unsigned i=0;i<JOB_BATCH;i+=4,p+=4){
#define LOAD(k) _mm_loadu_si128((const __m128i *)(p+(k)))
        __m128i a=_mm_add_epi32(LOAD(0),LOAD(4)),b=_mm_add_epi32(LOAD(1),LOAD(3)),c=LOAD(2);
        a=_mm_add_epi32(a,_mm_slli_epi32(c,1));
        b=_mm_slli_epi32(_mm_add_epi32(b,c),2);
        sum=_mm_add_epi32(sum,_mm_srli_epi32(_mm_add_epi32(a,b),4));
#undef LOAD
    }
    return fir_sum(sum);
}
static __attribute__((noinline,target("avx2"))) uint32_t fir_avx2(const uint32_t *p){
    __m256i sum=_mm256_setzero_si256();
    for(unsigned i=0;i<JOB_BATCH;i+=8,p+=8){
#define LOAD(k) _mm256_loadu_si256((const __m256i *)(p+(k)))
        __m256i a=_mm256_add_epi32(LOAD(0),LOAD(4)),b=_mm256_add_epi32(LOAD(1),LOAD(3)),c=LOAD(2);
        a=_mm256_add_epi32(a,_mm256_slli_epi32(c,1));
        b=_mm256_slli_epi32(_mm256_add_epi32(b,c),2);
        sum=_mm256_add_epi32(sum,_mm256_srli_epi32(_mm256_add_epi32(a,b),4));
#undef LOAD
    }
    return fir_sum(_mm_add_epi32(_mm256_castsi256_si128(sum),_mm256_extracti128_si256(sum,1)));
}
// All intermediate integers fit in 20 bits. Floor before accumulating,
// so each float lane sums at most 128 * 65535, exactly representable.
static __attribute__((noinline,target("avx,fma"))) uint32_t fir_fma(const uint32_t *p){
    __m256 sum=_mm256_setzero_ps();
    for(unsigned i=0;i<JOB_BATCH;i+=8,p+=8){
#define LOAD(k) _mm256_cvtepi32_ps(_mm256_loadu_si256((const __m256i *)(p+(k))))
        __m256 a=_mm256_add_ps(LOAD(0),LOAD(4)),b=_mm256_add_ps(LOAD(1),LOAD(3));
        __m256 y=_mm256_fmadd_ps(b,_mm256_set1_ps(4),a);
        y=_mm256_fmadd_ps(LOAD(2),_mm256_set1_ps(6),y);
        sum=_mm256_add_ps(sum,_mm256_floor_ps(_mm256_mul_ps(y,_mm256_set1_ps(0.0625f))));
#undef LOAD
    }
    __m256i x=_mm256_cvttps_epi32(sum);
    return fir_sum(_mm_add_epi32(_mm256_castsi256_si128(x),_mm256_extractf128_si256(x,1)));
}
static inline uint32_t fir_run(unsigned path,const uint32_t *p){
    if(path==FIR_AVX2)return fir_avx2(p);
    if(path==FIR_FMA)return fir_fma(p);
    return fir_sse2(p);
}
#endif
