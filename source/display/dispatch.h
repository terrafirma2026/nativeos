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
    {
        const PixelOps *v=&neon_pixels;
#else
    for(unsigned i=0;i<sizeof(pixel_candidates)/sizeof(*pixel_candidates);i++){
        if(!(features&pixel_candidates[i].bit))continue;
        const PixelOps *v=&pixel_candidates[i].ops;
#endif
#define PICK(member,id) do{if(v->member){ \
        uint64_t t=pixel_cost(v,id); \
        if(t&&t<best[id]){best[id]=t;pixel_ops.member=v->member;} \
    }}while(0)
        PICK(fill,PX_FILL);
        PICK(blend,PX_BLEND);
        PICK(copy,PX_COPY);
        PICK(stream,PX_STREAM);
        PICK(compare,PX_COMPARE);
#undef PICK
    }
}
#endif

static inline void pixel_fill(uint32_t *d,unsigned n,uint32_t c){
#ifdef DISPLAY_SIMD
    if(n>=32&&pixel_ops.fill){
        unsigned m=n&~15u;
        pixel_ops.fill(d,m,c);d+=m;n-=m;
        if(!n)return;
    }
#endif
    fill_base(d,n,c);
}
static inline void pixel_blend(uint32_t *d,unsigned n,uint32_t c,unsigned a){
#ifdef DISPLAY_SIMD
    if(n>=32&&pixel_ops.blend){
        unsigned m=n&~15u;
        pixel_ops.blend(d,m,c,a);d+=m;n-=m;
        if(!n)return;
    }
#endif
    blend_base(d,n,c,a);
}
static inline void pixel_copy(uint32_t *d,const uint32_t *s,unsigned n){
#ifdef DISPLAY_SIMD
    if(n>=32&&pixel_ops.copy){
        unsigned m=n&~15u;
        pixel_ops.copy(d,s,m);d+=m;s+=m;n-=m;
        if(!n)return;
    }
#endif
    copy_base(d,s,n);
}
