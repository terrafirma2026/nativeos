#pragma once
#include "pixels.h"
static inline void fill_base(uint32_t *d,unsigned n,uint32_t c){
    for(unsigned i=0;i<n;i++)d[i]=c;
}
static inline void blend_base(uint32_t *d,unsigned n,uint32_t c,unsigned a){
    for(unsigned i=0;i<n;i++)d[i]=tint(d[i],c,a);
}
static inline void copy_base(uint32_t *d,const uint32_t *s,unsigned n){
    for(unsigned i=0;i<n;i++)d[i]=s[i];
}
#ifdef DISPLAY_SIMD
static PixelOps pixel_ops;
#ifdef __aarch64__
extern const PixelOps neon_pixels;
static inline uint64_t pixel_time(void){
    uint64_t t;
    __asm__ volatile("isb; mrs %0,cntvct_el0; isb":"=r"(t)::"memory");
    return t;
}
#else
#include "x86.h"
#define pixel_time ordered_time
#endif
// Choose per operation once, using private RAM. No scanout reads or
// per-frame feature probes. The median rejects a single interrupted run.
enum { PX_FILL,PX_BLEND,PX_COPY,PX_STREAM,PX_COMPARE,PX_COUNT };
// Keep one timing routine instead of compiler-generated clones per operation.
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noipa))
#else
__attribute__((noinline))
#endif
static uint64_t pixel_cost(const PixelOps *ops,unsigned op){
    enum { N=256 };
    _Alignas(64) uint32_t dst[N],src[N],old[N];
    for(unsigned i=0;i<N;i++){
        dst[i]=src[i]=0x314159u*i;
        old[i]=src[i]^(i%17==0);
    }
    uint64_t times[3];
    for(unsigned i=0;i<3;i++){
        uint64_t start=pixel_time();
        for(unsigned k=0;k<8;k++){
            switch(op){
            case PX_FILL:ops->fill(dst,N,0x912374);break;
            case PX_BLEND:ops->blend(dst,N,0x912374,101);break;
            case PX_COPY:ops->copy(dst,src,N);break;
            case PX_STREAM:ops->stream(dst,src,NULL,N);break;
            case PX_COMPARE:ops->compare(dst,src,old,N);break;
            }
        }
        if(op>=PX_STREAM)display_finish();
        uint64_t dt=pixel_time()-start;
        unsigned j=i;
        while(j&&times[j-1]>dt){times[j]=times[j-1];j--;}
        times[j]=dt;
    }
    return times[1];
}
static int faster(const PixelOps *ops,unsigned op,uint64_t *best){
    uint64_t t=pixel_cost(ops,op);
    if(!t||t>=best[op])return 0;
    best[op]=t;
    return 1;
}
static void consider_pixels(const PixelOps *v,uint64_t *best){
    if(v->fill&&faster(v,PX_FILL,best))pixel_ops.fill=v->fill;
    if(v->blend&&faster(v,PX_BLEND,best))pixel_ops.blend=v->blend;
    if(v->copy&&faster(v,PX_COPY,best))pixel_ops.copy=v->copy;
    if(v->stream&&faster(v,PX_STREAM,best))pixel_ops.stream=v->stream;
    if(v->compare&&faster(v,PX_COMPARE,best))pixel_ops.compare=v->compare;
}
static void pixel_select(unsigned features){
    pixel_ops=(PixelOps){0};
#ifdef __i386__
    stream_fence=!!(features&SIMD_SSE2);
#endif
    if(!features)return;
    const PixelOps base={fill_base,blend_base,copy_base,store_base,store_base};
    uint64_t best[PX_COUNT];
    for(unsigned i=0;i<PX_COUNT;i++)best[i]=pixel_cost(&base,i);
#ifdef __aarch64__
    consider_pixels(&neon_pixels,best);
#else
    for(unsigned i=0;i<sizeof(pixel_candidates)/sizeof(*pixel_candidates);i++)
        if(features&pixel_candidates[i].bit)consider_pixels(&pixel_candidates[i].ops,best);
#endif
}
#else
static const PixelOps pixel_ops={0};
#endif

// Each implementation accepts multiples of 16 pixels. Keep short runs inline.
static inline unsigned pixel_bulk(unsigned n){return n>=32?n&~15u:0;}
static inline void pixel_fill(uint32_t *d,unsigned n,uint32_t c){
    unsigned m=pixel_ops.fill?pixel_bulk(n):0;
    if(m)pixel_ops.fill(d,m,c);
    fill_base(d+m,n-m,c);
}
static inline void pixel_blend(uint32_t *d,unsigned n,uint32_t c,unsigned a){
    unsigned m=pixel_ops.blend?pixel_bulk(n):0;
    if(m)pixel_ops.blend(d,m,c,a);
    blend_base(d+m,n-m,c,a);
}
static inline void pixel_copy(uint32_t *d,const uint32_t *s,unsigned n){
    unsigned m=pixel_ops.copy?pixel_bulk(n):0;
    if(m)pixel_ops.copy(d,s,m);
    copy_base(d+m,s+m,n-m);
}
