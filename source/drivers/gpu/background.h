#pragma once
#include "../../display/span.h"
typedef struct { Display fb; unsigned x,y; } GpuHead;
static struct {
    GpuHead heads[DISPLAY_MAX];
    unsigned count,primary,wall_w,wall_h;
} outputs;
// Centre crop to each active output. One 16.16 step for both axes
// preserves aspect ratio, with no division inside the pixel loop.
static void output_background(const uint32_t *base,unsigned x,unsigned y,unsigned n,uint32_t *row){
    unsigned w=outputs.wall_w,h=outputs.wall_h;
    const GpuHead fallback={.fb=screen};
    if(outputs.count>1)for(unsigned k=0;k<n;k++)row[k]=0; // gaps between outputs
    unsigned count=outputs.count?outputs.count:1;
    for(unsigned i=0;i<count;i++){
        const GpuHead *o=outputs.count?outputs.heads+i:&fallback;
        unsigned dw=o->fb.width,dh=o->fb.height;
        if(y-o->y>=dh)continue;
        unsigned l=x>o->x?x:o->x,r=o->x+dw;
        if(r>x+n)r=x+n;
        if(l>=r)continue;
        unsigned step=w*dh<h*dw?(w<<16)/dw:(h<<16)/dh;
        unsigned u=((w<<16)-step*(dw-1))/2+(l-o->x)*step;
        unsigned v=((h<<16)-step*(dh-1))/2+(y-o->y)*step;
        const uint32_t *src=base+(v>>16)*w;
        for(unsigned k=l;k<r;k++,u+=step)row[k-x]=src[u>>16];
    }
}
#define NATIVE_BACKGROUND 1
