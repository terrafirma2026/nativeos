// Software writes to the physical display. Callers submit
// bounded horizontal spans in display byte order. No framebuffer reads.
#ifndef LAB_SPAN_H
#define LAB_SPAN_H
#include "frame.h"
#ifdef __SSE2__
#include <emmintrin.h>
#endif
#ifdef PANEL_TEST
static uint64_t writes;
#define COUNT_PIXELS(n) (writes+=(n))
#else
#define COUNT_PIXELS(n) ((void)0)
#endif
#if defined(DISPLAY_SIMD) && defined(__i386__)
static int stream_fence;
#endif
static inline void display_finish(void){
#ifdef __SSE2__
    _mm_sfence();
#elif defined(DISPLAY_SIMD) && defined(__i386__)
    if(stream_fence)__asm__ volatile("sfence":::"memory");
#endif
}

// A null previous span means the producer already knows this span is
// dirty, as on the first frame. Compare live content here.
static inline void store_base(uint32_t *dst,const uint32_t *src,const uint32_t *old,unsigned n){
    unsigned i=0;
#ifdef __SSE2__
    if(!old){
        for(;i<n&&((uintptr_t)(dst+i)&15);i++)dst[i]=src[i];
        for(;i+16<=n;i+=16){
            const __m128i *s=(const __m128i *)(src+i);
            __m128i *p=(__m128i *)(dst+i);
            _mm_stream_si128(p,_mm_loadu_si128(s));
            _mm_stream_si128(p+1,_mm_loadu_si128(s+1));
            _mm_stream_si128(p+2,_mm_loadu_si128(s+2));
            _mm_stream_si128(p+3,_mm_loadu_si128(s+3));
        }
        for(;i<n;i++)dst[i]=src[i];
        COUNT_PIXELS(n);
        return;
    }
#endif
    while(i<n){
#ifdef __SSE2__
        if(n-i>=16){
            const __m128i *s=(const __m128i *)(src+i);
            __m128i a=_mm_loadu_si128(s),b=_mm_loadu_si128(s+1);
            __m128i c=_mm_loadu_si128(s+2),d=_mm_loadu_si128(s+3);
            const __m128i *o=(const __m128i *)(old+i);
            __m128i m0=_mm_cmpeq_epi32(a,_mm_loadu_si128(o));
            __m128i m1=_mm_cmpeq_epi32(b,_mm_loadu_si128(o+1));
            __m128i m2=_mm_cmpeq_epi32(c,_mm_loadu_si128(o+2));
            __m128i m3=_mm_cmpeq_epi32(d,_mm_loadu_si128(o+3));
            unsigned same=_mm_movemask_epi8(_mm_packs_epi16(_mm_packs_epi32(m0,m1),_mm_packs_epi32(m2,m3)));
            if(!same&&!((uintptr_t)(dst+i)&63)){
                __m128i *p=(__m128i *)(dst+i);
                _mm_stream_si128(p,a);_mm_stream_si128(p+1,b);
                _mm_stream_si128(p+2,c);_mm_stream_si128(p+3,d);
                COUNT_PIXELS(16);
            }else for(unsigned diff=(~same)&65535;diff;diff&=diff-1){
                unsigned j=i+__builtin_ctz(diff);
                ((volatile uint32_t *)dst)[j]=src[j];
                COUNT_PIXELS(1);
            }
            i+=16;
        }else
#endif
        {
            if(!old||old[i]!=src[i]){
                ((volatile uint32_t *)dst)[i]=src[i];
                COUNT_PIXELS(1);
            }
            i++;
        }
    }
}
#include "dispatch.h"
static inline void display_write(const Display *out,unsigned x,unsigned y,const uint32_t *src,
                                const uint32_t *old,unsigned n){
    if(y>=out->height||x>=out->width)return;
    if(n>out->width-x)n=out->width-x;
    uint32_t *dst=out->pixels+(uint64_t)y*out->pitch+x;
#ifdef DISPLAY_SIMD
    // Avoid mixing ordinary and streaming stores in the same cache line.
    if(n>=64&&!(n&15)&&!((uintptr_t)dst&63)){
        PixelStore store=old?pixel_ops.compare:pixel_ops.stream;
        if(store){store(dst,src,old,n);return;}
    }
#endif
    store_base(dst,src,old,n);
}
static inline void display_span(unsigned x,unsigned y,const uint32_t *src,
                                const uint32_t *old,unsigned n){
    display_write(&screen,x,y,src,old,n);
}
#endif
