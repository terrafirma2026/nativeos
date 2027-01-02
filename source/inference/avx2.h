#pragma once
#include <immintrin.h>
#include "../core/cpu/int8_block.h"

// One shared multiply for inference and the raw throughput diagnostic.
// The high discarded bit rounds ties toward +infinity without overflowing
// INT32. A logical shift by UINT_MAX yields zero for unscaled outputs.
#define AVX_BLOCK __attribute__((target("avx2"),always_inline)) static inline
AVX_BLOCK __m256i infer_round(__m256i v,unsigned s){
    __m256i bit=_mm256_srl_epi32(v,_mm_cvtsi32_si128(s-1));
    return _mm256_add_epi32(_mm256_sra_epi32(v,_mm_cvtsi32_si128(s)),
                            _mm256_and_si256(bit,_mm256_set1_epi32(1)));
}
AVX_BLOCK void infer_store(uint8_t *p,__m256i x,__m256i y,const InferLayer *d){
    __m256i q=_mm256_packs_epi32(infer_round(x,d->shift),infer_round(y,d->shift));
    q=_mm256_permute4x64_epi64(q,0xd8);
    q=_mm256_adds_epi16(q,_mm256_set1_epi16(d->output_zero));
    _mm_storeu_si128((__m128i *)p,_mm_packus_epi16(_mm256_castsi256_si128(q),
                                                    _mm256_extracti128_si256(q,1)));
}
AVX_BLOCK void infer_block(const uint8_t *a,const int8_t *w,int32_t *sum,
                           unsigned n,const InferLayer *d,uint8_t *out,unsigned count,unsigned rows){
    const __m256i one=_mm256_set1_epi16(1);
    __m256i x0=_mm256_load_si256((const __m256i *)sum),y0=_mm256_load_si256((const __m256i *)(sum+8));
    __m256i x1=x0,x2=x0,x3=x0,x4=x0,y1=y0,y2=y0,y3=y0,y4=y0;
    const uint8_t *end=a+(n&~3u);
    #pragma GCC unroll 2
    for(;a!=end;a+=4,w+=64){
        __m256i l=_mm256_load_si256((const __m256i *)w);
        __m256i h=_mm256_load_si256((const __m256i *)(w+32));
        U8_ROW(0,a);
        if(rows>=4){
            U8_ROW(1,a+n);U8_ROW(2,a+2*n);U8_ROW(3,a+3*n);
            if(rows==5)U8_ROW(4,a+4*n);
        }
    }
    if(rows>=4){
        infer_store(out,x0,y0,d);
        infer_store(out+d->outputs,x1,y1,d);
        infer_store(out+2*d->outputs,x2,y2,d);
        infer_store(out+3*d->outputs,x3,y3,d);
        if(rows==5)infer_store(out+4*d->outputs,x4,y4,d);
    }else{
        if(n&3){
            // The packed weights have a complete last group. Only load
            // the remaining activation bytes, zeroing absent products.
            uint32_t tail=0;
            if(n&2)__builtin_memcpy(&tail,a,2);
            if(n&1)tail|=(uint32_t)a[(n&2)]<<((n&2)*8);
            __m256i l=_mm256_load_si256((const __m256i *)w);
            __m256i h=_mm256_load_si256((const __m256i *)(w+32));
            U8_ROW(0,&tail);
        }
        if(out){
            if(count==INFER_COLS)infer_store(out,x0,y0,d);
            else{
                uint8_t tmp[INFER_COLS];
                infer_store(tmp,x0,y0,d);
                __builtin_memcpy(out,tmp,count);
            }
        }else{
            _mm256_store_si256((__m256i *)sum,x0);
            _mm256_store_si256((__m256i *)(sum+8),y0);
        }
    }
}
#undef AVX_BLOCK
__attribute__((target("avx2")))
static void infer_avx2(const InferLayer *d,const uint8_t *a,const int8_t *w,
                       int32_t *sum,unsigned n,uint8_t *out,unsigned count){
    if(d->height==5&&out)infer_block(a,w,sum,n,d,out,count,5);
    else if(d->height==4&&out)infer_block(a,w,sum,n,d,out,count,4);
    else infer_block(a,w,sum,n,d,out,count,1);
}
static inline void infer_select_rows(InferLayer *l,unsigned rows,unsigned lanes){
    if(l->kernel!=infer_avx2||l->outputs%INFER_COLS||
       l->stride!=l->inputs||l->stride>INFER_STEP/4)return;
    if(lanes>1&&rows%5==0&&l->tiles/5>=lanes)l->height=5;
    else if(rows%4==0&&l->tiles/4>=lanes)l->height=4;
    l->tiles/=l->height;
    // Up to eight tiles share one packed weight block. Keep whole
    // bands within each worker's contiguous output range.
    if(l->height>1){
        unsigned groups=rows/l->height;
        while(l->band_shift<3&&groups%(lanes<<(l->band_shift+1))==0)l->band_shift++;
    }
}
