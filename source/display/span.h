// Software writes to the physical display. Callers submit
// bounded horizontal spans in display byte order. No framebuffer reads.
#pragma once
#include "pixels.h"
#if defined(__SSE2__) || (defined(DISPLAY_SIMD) && defined(__i386__))
#include <emmintrin.h>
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

#if defined(__SSE2__) || (defined(DISPLAY_SIMD) && defined(__i386__))
// Also available to i686 through boot selection on CPUs with SSE2.
static __attribute__((target("sse2"))) void store_sse2(uint32_t *d,const uint32_t *s,
                                                        const uint32_t *old,unsigned n){
    for(unsigned i=0;i<n;i+=16){
        const __m128i *src=(const __m128i *)(s+i);
        __m128i a=_mm_loadu_si128(src),b=_mm_loadu_si128(src+1);
        __m128i c=_mm_loadu_si128(src+2),e=_mm_loadu_si128(src+3);
        if(old){
            const __m128i *o=(const __m128i *)(old+i);
            __m128i ab=_mm_packs_epi32(_mm_cmpeq_epi32(a,_mm_loadu_si128(o)),
                                       _mm_cmpeq_epi32(b,_mm_loadu_si128(o+1)));
            __m128i ce=_mm_packs_epi32(_mm_cmpeq_epi32(c,_mm_loadu_si128(o+2)),
                                       _mm_cmpeq_epi32(e,_mm_loadu_si128(o+3)));
            unsigned diff=0xffffu^_mm_movemask_epi8(_mm_packs_epi16(ab,ce));
            if(diff!=0xffffu||((uintptr_t)(d+i)&63)){
                store_mask(d+i,s+i,diff);
                continue;
            }
        }
        __m128i *p=(__m128i *)(d+i);
        _mm_stream_si128(p,a);_mm_stream_si128(p+1,b);
        _mm_stream_si128(p+2,c);_mm_stream_si128(p+3,e);
        COUNT_PIXELS(16);
    }
}
#endif
#ifdef __SSE2__
static inline void store_base(uint32_t *d,const uint32_t *s,const uint32_t *old,unsigned n){
    if(!old){
        while(n&&((uintptr_t)d&15)){*d++=*s++;n--;COUNT_PIXELS(1);}
    }
    unsigned m=n&~15u;
    if(m)store_sse2(d,s,old,m);
    store_tail(d+m,s+m,old?old+m:NULL,n-m);
}
#else
#define store_base store_tail
#endif
#include "dispatch.h"
static inline void display_write(const Display *out,unsigned x,unsigned y,const uint32_t *src,
                                const uint32_t *old,unsigned n){
    // Both scenes can borrow the same unchanged background row.
    if(src==old||y>=out->height||x>=out->width)return;
    if(n>out->width-x)n=out->width-x;
    uint32_t *dst=out->pixels+(uint64_t)y*out->pitch+x;
    // Avoid mixing ordinary and streaming stores in the same cache line.
    if(n>=64&&!(n&15)&&!((uintptr_t)dst&63)){
        PixelStore store=old?pixel_ops.compare:pixel_ops.stream;
        if(store){store(dst,src,old,n);return;}
    }
    store_base(dst,src,old,n);
}
static inline void display_span(unsigned x,unsigned y,const uint32_t *src,
                                const uint32_t *old,unsigned n){
    display_write(&screen,x,y,src,old,n);
}
