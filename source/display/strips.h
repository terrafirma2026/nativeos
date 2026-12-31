// Live compositor. A static wallpaper is optional. The caller supplies immutable old
// and new scene snapshots plus all dirty regions (old and new bounds).
#ifndef LAB_STRIPS_H
#define LAB_STRIPS_H
#include <stddef.h>
#include "span.h"
enum { STRIP_WIDTH=256 };
typedef struct { uint32_t before[STRIP_WIDTH],after[STRIP_WIDTH]; } Strips;
typedef struct { int x,y,w,h; } Damage;
typedef void (*Layers)(const void *scene,unsigned x,unsigned y,unsigned n,uint32_t *pixels);

// No hardware framebuffer reads. Reconstruct both strips from RAM.
// A null previous scene forces every requested pixel to be written.
#ifndef DISPLAY_WAKE
#define DISPLAY_WAKE() 0
#endif
#ifndef DISPLAY_DUE
#define DISPLAY_DUE() 0
#endif
typedef struct {unsigned region,row,column;uint64_t wake;} StripCursor;
static inline int compose_layers(Strips *work,const uint32_t *base,Layers underlay,
                                 Layers paint,const void *previous,const void *next,
                                const Damage *regions,unsigned count,StripCursor *cursor){
    // A timer may have fired before the caller captured the IRQ counters.
    // Check once per slice. Later arrivals are caught between strips.
    if(cursor&&DISPLAY_DUE())return 0;
    int changed=0;
    for(unsigned i=cursor?cursor->region:0;i<count;i++){
        Damage r=regions[i];
        int64_t l=r.x,t=r.y,b=t+r.h,e=l+r.w;
        if(l<0)l=0;
        if(t<0)t=0;
        if(e>screen.width)e=screen.width;
        if(b>screen.height)b=screen.height;
        if(l>=e||t>=b)continue;
        if(cursor&&cursor->row){t=cursor->row;cursor->row=0;}
        for(unsigned row=t;row<b;row++){
            unsigned y=row;
#ifdef NATIVE_OUTPUT
            // On a single live scanout, start a large update behind the
            // scanline. Keep row (the resume cursor) in logical order.
            unsigned top=r.y>0?(unsigned)r.y:0;
            if(b-top>=128&&raster_origin>top&&raster_origin<(unsigned)b){
                y+=raster_origin-top;
                if(y>=(unsigned)b)y-=b-top;
            }
#endif
            unsigned x=l;
            if(cursor&&cursor->column){x=cursor->column;cursor->column=0;}
            while(x<e){
                // Skip spans already submitted by an overlapping rectangle.
                unsigned end=e,skip=x;
                for(unsigned j=0;j<i;j++){
                    Damage q=regions[j];
                    if((int64_t)y<q.y||(int64_t)y>=(int64_t)q.y+q.h||q.w<=0)continue;
                    int64_t finish=(int64_t)q.x+q.w;
                    if(q.x<=(int64_t)x){
                        if(finish>skip)skip=finish;
                    }else if(q.x<(int64_t)end)end=q.x;
                }
                if(skip>x){x=skip;continue;}
                while(x<end){
                    unsigned n=end-x;
                    if(n>STRIP_WIDTH)n=STRIP_WIDTH;
                    uint64_t pos=(uint64_t)y*screen.width+x;
                    uint32_t *old=work->before;
#ifdef NATIVE_BACKGROUND
                    if(base&&outputs.wall_w&&outputs.wall_h&&
                       (outputs.count>1||screen.width!=outputs.wall_w||screen.height!=outputs.wall_h))
                        output_background(base,x,y,n,work->after);
                    else
#endif
                    if(base&&n>=32)pixel_copy(work->after,base+pos,n);
                    else for(unsigned k=0;k<n;k++)work->after[k]=base?base[pos+k]:0;
                    if(underlay)underlay(NULL,x,y,n,work->after);
                    if(previous){
                        for(unsigned k=0;k<n;k++)old[k]=work->after[k];
                        paint(previous,x,y,n,old);
                    }
                    paint(next,x,y,n,work->after);
#ifdef NATIVE_OUTPUT
                    if(outputs.count>1)output_span(x,y,work->after,previous?old:0,n);
                    else
#endif
                    display_span(x,y,work->after,previous?old:0,n);
                    x+=n;
                    changed=1;
                    if(cursor&&x<e&&(DISPLAY_WAKE()!=cursor->wake||DISPLAY_DUE())){
                        cursor->region=i;
                        cursor->row=row;
                        cursor->column=x;
                        display_finish();
                        return 0;
                    }
                }
            }
            // Even entirely covered rows must let the dispatcher run.
            if(cursor&&(DISPLAY_WAKE()!=cursor->wake||DISPLAY_DUE())){
                cursor->region=i;
                cursor->row=row+1;
                if(changed)display_finish();
                return 0;
            }
        }
    }
    if(changed)display_finish();
    return 1;
}
static inline int compose_slice(Strips *work,const uint32_t *base,
                                Layers paint,const void *previous,const void *next,
                                const Damage *regions,unsigned count,StripCursor *cursor){
    return compose_layers(work,base,NULL,paint,previous,next,regions,count,cursor);
}
#endif
