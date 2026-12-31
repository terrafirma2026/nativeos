// Only the renderer owns these operations. A null entry keeps the inline path.
#pragma once
#include "frame.h"
#ifdef PANEL_TEST
static uint64_t writes;
#define COUNT_PIXELS(n) (writes+=(n))
#else
#define COUNT_PIXELS(n) ((void)0)
#endif
// Compare only against the retained scene. Never read the scanout page.
static inline void store_tail(uint32_t *d,const uint32_t *s,const uint32_t *old,unsigned n){
    for(unsigned i=0;i<n;i++)if(!old||s[i]!=old[i]){
        ((volatile uint32_t *)d)[i]=s[i];
        COUNT_PIXELS(1);
    }
}

static inline void store_mask(uint32_t *d,const uint32_t *s,unsigned mask){
    for(;mask;mask&=mask-1){
        unsigned j=__builtin_ctz(mask);
        ((volatile uint32_t *)d)[j]=s[j];
        COUNT_PIXELS(1);
    }
}
typedef void (*PixelFill)(uint32_t *,unsigned,uint32_t);
typedef void (*PixelBlend)(uint32_t *,unsigned,uint32_t,unsigned);
typedef void (*PixelCopy)(uint32_t *,const uint32_t *,unsigned);
typedef void (*PixelStore)(uint32_t *,const uint32_t *,const uint32_t *,unsigned);
typedef struct {
    PixelFill fill;
    PixelBlend blend;
    PixelCopy copy;
    PixelStore stream,compare;
} PixelOps;
