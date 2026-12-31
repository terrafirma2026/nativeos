#ifndef LAB_SIMD_H
#define LAB_SIMD_H
#include <stdint.h>
#include "page.h"

enum { SIMD_SSE2=1, SIMD_AVX=2, SIMD_AVX2=4, SIMD_FMA=8, SIMD_AVX512=16 };
enum { FIR_SSE2, FIR_AVX2, FIR_FMA, FIR_PATHS };
typedef struct {
    uint32_t bits,enabled,verified,selected;
    uint64_t xcr0,cycles[FIR_PATHS];
} Simd;
_Static_assert(JOB_SIMD+sizeof(Simd)<=AP_ACK,"SIMD report crosses speed reply");
static inline unsigned simd_mask(unsigned leaf1,unsigned leaf7,uint64_t xcr0){
    const unsigned avx=(1u<<26)|(1u<<27)|(1u<<28);
    if((leaf1&avx)!=avx||(xcr0&7)!=7)return SIMD_SSE2;
    return SIMD_SSE2|SIMD_AVX|((leaf7&32)?SIMD_AVX2:0)|((leaf1&4096)?SIMD_FMA:0)|
           (((leaf7&(1u<<16))&&(xcr0&0xe0)==0xe0)?SIMD_AVX512:0);
}
void simd_setup(Simd *out);
unsigned worker_step(uint8_t *page);
void copy_select(unsigned features);
#endif
