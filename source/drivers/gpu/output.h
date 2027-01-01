// GpuHead routing stays below the scene recorder. A single monitor still
// takes the original contiguous span path, without a per-pixel lookup.
#include "pointer.h"

static void output_span(unsigned x,unsigned y,const uint32_t *src,const uint32_t *old,unsigned n){
    for(unsigned i=0;i<outputs.count;i++){
        const GpuHead *o=outputs.heads+i;
        if(y-o->y>=o->fb.height)continue;
        unsigned l=x>o->x?x:o->x,r=o->x+o->fb.width;
        if(r>x+n)r=x+n;
        if(l>=r)continue;
        display_write(&o->fb,l-o->x,y-o->y,src+(l-x),old?old+(l-x):NULL,r-l);
    }
}
#define NATIVE_HEADS 1
#ifndef NATIVE_ARM64
static unsigned raster_origin;
#define NATIVE_OUTPUT 1
#endif
