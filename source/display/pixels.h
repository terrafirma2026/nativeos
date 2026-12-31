// Only the renderer owns these operations. A null entry keeps the inline path.
#pragma once
#include "frame.h"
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
