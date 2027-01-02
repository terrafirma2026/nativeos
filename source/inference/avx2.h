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
                           unsigned n,const InferLayer *d,uint8_t *restrict out,unsigned count,
                           unsigned rows,const InferWindow *window){
    const __m256i one=_mm256_set1_epi16(1);
    __m256i x0=_mm256_load_si256((const __m256i *)sum),y0=_mm256_load_si256((const __m256i *)(sum+8));
    __m256i x1=x0,x2=x0,x3=x0,x4=x0,y1=y0,y2=y0,y3=y0,y4=y0;
    // Each packed weight group feeds one, four or five outputs. Dense
    // input is one span. A 3x3 filter walks three spans at the input pitch.
    // All callers specialise the shape at compile time.
    // A strided group can end with fewer than four windows. All other
    // multi-row calls always have full rows and columns.
    unsigned valid=window?count:rows;
    unsigned pitch=window?window->width*window->channels:0;
    unsigned step=window?window->sx*window->channels:n;
    unsigned dx1=valid>1?step:0,dx2=valid>2?2*step:0,dx3=valid>3?3*step:0;
    for(unsigned j=0;j<(window?3u:1u);j++){
        const uint8_t *p=a+j*pitch;
        #pragma GCC unroll 1
        for(unsigned i=0;i<(n&~3u);i+=4,w+=64){
            __m256i l=_mm256_load_si256((const __m256i *)w);
            __m256i h=_mm256_load_si256((const __m256i *)(w+32));
            U8_ROW(0,p+i);
            if(rows>=4){
                U8_ROW(1,p+i+dx1);U8_ROW(2,p+i+dx2);U8_ROW(3,p+i+dx3);
                if(rows==5)U8_ROW(4,p+i+4*n);
            }
        }
    }
    if(rows>=4){
        infer_store(out,x0,y0,d);
        if(valid>1)infer_store(out+d->outputs,x1,y1,d);
        if(valid>2)infer_store(out+2*d->outputs,x2,y2,d);
        if(valid>3)infer_store(out+3*d->outputs,x3,y3,d);
        if(rows==5)infer_store(out+4*d->outputs,x4,y4,d);
    }else{
        if(n&3){
            // The packed weights have a complete last group. Only load
            // the remaining activation bytes, zeroing absent products.
            a+=n&~3u;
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
__attribute__((target("avx2"),noinline,aligned(64)))
static void infer_four(const InferLayer *d,const uint8_t *a,const int8_t *w,
                       int32_t *sum,unsigned n,uint8_t *restrict out){
    infer_block(a,w,sum,n,d,out,INFER_COLS,4,NULL);
}
// Four adjacent windows share the same bias, weights and output layout.
__attribute__((target("avx2")))
static int infer_conv_quad(InferLane *lane,unsigned group,unsigned col){
    const InferBatch *b=lane->batch;
    const InferLayer *d=b->layer;
    const InferWindow *g=d->window;
    unsigned groups=(g->out_width+3)/4,y=group/groups,x=group%groups*4;
    const uint8_t *src=b->src+(y*g->sy*g->width+x*g->sx)*g->channels;
    uint8_t *out=b->dst+(y*g->out_width+x)*d->outputs+col;
    const int8_t *w=d->weights+col*d->stride;
    if(g->channels==1){
        // 5x5 luma patches need three zero bytes after the last pixel.
        uint8_t a[4*28];
        for(unsigned i=0;i<4;i++){
            uint8_t *row=a+28*i;
            __builtin_memset(row+24,0,4);
            for(unsigned j=0;j<5;j++)__builtin_memcpy(row+5*j,src+i*g->sx+j*g->width,5);
        }
        infer_four(d,a,w,d->bias+col,28,out);
    }else infer_block(src,w,d->bias+col,3*g->channels,d,out,g->out_width-x,4,g);
    return ++lane->tile<lane->limit;
}
// Eight independent 16-byte dots. Horizontal sums stay within each
// 128-bit half, so interleave the even and odd rows before quantising.
AVX_BLOCK __m256i infer_scores(const uint8_t *a,__m256i w,__m256i bias){
    __m256i s[4];
    for(unsigned i=0;i<4;i++){
        __m256i v=_mm256_loadu_si256((const __m256i *)(a+32*i));
        s[i]=_mm256_madd_epi16(_mm256_maddubs_epi16(v,w),_mm256_set1_epi16(1));
    }
    __m256i x=_mm256_hadd_epi32(_mm256_hadd_epi32(s[0],s[1]),_mm256_hadd_epi32(s[2],s[3]));
    return _mm256_add_epi32(bias,_mm256_permutevar8x32_epi32(x,_mm256_setr_epi32(0,4,1,5,2,6,3,7)));
}
#undef AVX_BLOCK
// The full five-row tile has no tail, partial sum or output-width checks.
__attribute__((target("avx2"),noinline,aligned(64)))
static void infer_five(const InferLayer *d,const uint8_t *a,const int8_t *w,
                       int32_t *sum,unsigned n,uint8_t *restrict out){
    infer_block(a,w,sum,n,d,out,INFER_COLS,5,NULL);
}
// Each centred byte times a signed byte fits a signed word, even at
// the extrema. Widen before adding so depthwise needs no pair restriction.
__attribute__((target("avx2")))
static inline void infer_channel_row(const InferLayer *l,const uint8_t *a,
                                     const int8_t *w,int32_t *sum,unsigned n){
    __m256i lo=_mm256_load_si256((const __m256i *)sum);
    __m256i hi=_mm256_load_si256((const __m256i *)(sum+8));
    const InferWindow *g=l->window;
    __m256i z=_mm256_set1_epi16(g->zero);
    for(unsigned i=0;i<n;i++){
        __m256i v=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i *)(a+i*g->channels)));
        if(w){
            __m256i s=_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(w+i*l->stride)));
            v=_mm256_mullo_epi16(_mm256_sub_epi16(v,z),s);
        }
        __m256i x=_mm256_cvtepi16_epi32(_mm256_castsi256_si128(v));
        __m256i y=_mm256_cvtepi16_epi32(_mm256_extracti128_si256(v,1));
        if(g->op==INFER_MAX_POOL){
            lo=_mm256_max_epi32(lo,x);hi=_mm256_max_epi32(hi,y);
        }else{
            lo=_mm256_add_epi32(lo,x);hi=_mm256_add_epi32(hi,y);
        }
    }
    _mm256_store_si256((__m256i *)sum,lo);
    _mm256_store_si256((__m256i *)(sum+8),hi);
}
__attribute__((target("avx2")))
static void infer_avx2(const InferLayer *d,const uint8_t *a,const int8_t *w,
                       int32_t *sum,unsigned n,uint8_t *out,unsigned count){
    if(d->height==16&&out){
        __m256i weights=_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)(w+16)));
        __m256i bias=_mm256_set1_epi32(sum[0]);
        infer_store(out,infer_scores(a,weights,bias),infer_scores(a+128,weights,bias),d);
    }else if(d->height==5&&out)infer_five(d,a,w,sum,n,out);
    else if(d->height==4&&out)infer_four(d,a,w,sum,n,out);
    else infer_block(a,w,sum,n,d,out,count,1,NULL);
}
static inline void infer_select_rows(InferLayer *l,unsigned rows,unsigned lanes){
    if(l->kernel==infer_avx2&&l->outputs==1&&l->inputs==16&&!(rows%16)){
        // Reuse padding in the first packed block for the contiguous vector.
        for(unsigned i=0;i<4;i++)__builtin_memcpy(l->weights+16+4*i,l->weights+64*i,4);
        l->height=16;l->tiles=rows/16;
        return;
    }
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
