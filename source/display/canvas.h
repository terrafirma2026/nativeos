// Retain bounded drawing instructions, never a copy of display memory.
// A layer is a contiguous set of commands with a stable position in the list.
// Record empty layers too so hidden controls do not renumber later ones.
#ifndef LAB_CANVAS_H
#define LAB_CANVAS_H
#include "strips.h"
#ifndef DISPLAY_OP_LIMIT
#define DISPLAY_OP_LIMIT 6144
#endif
enum { MAX_LAYERS=64, MAX_OPS=DISPLAY_OP_LIMIT };
// The last sample is the shared endpoint of the interpolated intervals.
enum { PLOTS=5, PLOT_POINTS=61, PLOT_STEP=6, SAMPLES=(PLOT_POINTS-1)*PLOT_STEP+1 };
// Only TRACE and IMAGE reference data outside the command itself.
enum { FILL, LETTER, POINTER, BLEND, TRACE, IMAGE };
// Images are immutable until the last referencing scene retires. The caller
// supplies pixels in output order and a nonzero row pitch measured in pixels.
enum { MAX_IMAGES=8 };
typedef struct {
    const uint32_t *pixels;
    uint32_t pitch;
    uint16_t width,height;
} GpuImage;
typedef struct {
    int16_t x,y,w,h;
    uint16_t kind,arg;
    uint32_t ink;
} DrawOp;
_Static_assert(sizeof(DrawOp)==16,"draw command must have no padding");
_Static_assert(MAX_LAYERS<=64,"scene cover mask");
_Static_assert(MAX_OPS<=UINT16_MAX,"layer command count");
typedef struct { Damage bounds; uint16_t first,count; } Layer;
enum { OP_GROUP=32 };
typedef struct {uint8_t top,bottom,left,right;} PixelBounds;
typedef struct {
    int x,floor,first,last;
    Damage view;
    uint32_t shade;
    uint8_t height[SAMPLES];
} Plot;
typedef struct {
    uint64_t covers;
    PixelBounds bands[MAX_OPS/OP_GROUP];
    Layer layers[MAX_LAYERS];
    DrawOp ops[MAX_OPS];
    Plot plots[PLOTS];
    GpuImage images[MAX_IMAGES];
    unsigned used,nlayers,nplots,nimages;
    int failed;
    uint8_t row_shift,col_shift;
} SceneList;
#include "engine.h"
typedef struct {
    Strips strips; // First so page alignment carries through to both rows.
    SceneList frames[2];
    SceneList *pages[2],*scratch;
    unsigned initialized;
    Damage dirty[MAX_LAYERS*2];
    const uint32_t *base;
    unsigned front;
    int valid;
} Canvas;
static Canvas *surface;
static SceneList *recording;
static inline uint64_t canvas_bytes(void){return sizeof(Canvas);}
static void canvas_init(uint32_t *mem){
    surface=(Canvas *)mem;
    surface->pages[0]=surface->frames;
    surface->pages[1]=surface->frames+1;
    surface->scratch=NULL;
    surface->initialized=0;
    surface->front=0;surface->valid=0;surface->base=0;
}
static inline void canvas_background(const uint32_t *pixels){
    // The caller owns the read-only, tightly packed image. A null base
    // is black. Re-submit after replacing its contents at the same address.
    surface->base=pixels;surface->valid=0;
}
static void begin_layer(void){
    if(recording->nlayers>=MAX_LAYERS){recording->failed=1;return;}
    recording->layers[recording->nlayers++]=(Layer){.first=recording->used};
}
static inline const SceneList *canvas_visible(void){return surface->pages[surface->front];}
static inline const SceneList *canvas_previous(void){
    return surface->pages[surface->front^(surface->scratch!=NULL)];
}
static void begin_frame(void){
    recording=surface->scratch?surface->scratch:surface->pages[surface->front^1];
    recording->used=recording->nlayers=recording->nplots=recording->nimages=0;
    recording->covers=0;
    recording->failed=0;
    begin_layer();
}
static inline void emit_op(int x,int y,int w,int h,unsigned kind,unsigned arg,uint32_t ink){
    if(w<=0||h<=0||x>=(int)screen.width||y>=(int)screen.height||
       (int64_t)x+w<=0||(int64_t)y+h<=0)return;
    if(recording->used>=MAX_OPS||w>32767||h>32767||x<-32768||y<-32768){
        recording->failed=1;return;
    }
    recording->ops[recording->used++]=(DrawOp){x,y,w,h,kind,arg,ink};
    Layer *l=recording->layers+recording->nlayers-1;
    Damage *r=&l->bounds;
    if(!l->count++){
        *r=(Damage){x,y,w,h};
        // A window or menu starts with a solid rectangle. Track only
        // large candidates, so small icons never add a scan per strip.
        if(kind==FILL&&recording->nlayers>1&&w>=128&&h>=32)recording->covers|=1ull<<(recording->nlayers-1);
    }else{
        if(x<r->x){r->w+=r->x-x;r->x=x;}
        if(y<r->y){r->h+=r->y-y;r->y=y;}
        if(x+w>r->x+r->w)r->w=x+w-r->x;
        if(y+h>r->y+r->h)r->h=y+h-r->y;
    }
}
static inline void gpu_fill(int x,int y,int w,int h,uint32_t ink){
    emit_op(x,y,w,h,FILL,0,ink);
}
static inline void gpu_blend(int x,int y,int w,int h,uint32_t ink,unsigned opacity){
    if(opacity>=256)gpu_fill(x,y,w,h,ink);
    else if(opacity)emit_op(x,y,w,h,BLEND,opacity,ink);
}
// The destination rectangle controls scaling. Alpha images use straight alpha.
static inline void gpu_blit(Damage dst,GpuImage src,int alpha){
    if(dst.w<=0||dst.h<=0)return;
    if(!src.pixels||!src.width||!src.height||src.width>src.pitch||
       (uint64_t)(src.height-1)*src.pitch+src.width>SIZE_MAX/4||
       recording->nimages>=MAX_IMAGES){recording->failed=1;return;}
    unsigned i=recording->nimages++;
    recording->images[i]=src;
    emit_op(dst.x,dst.y,dst.w,dst.h,IMAGE,i,!!alpha);
}
static int layer_matches(const SceneList *a,const SceneList *b,unsigned i){
    if(i>=a->nlayers||i>=b->nlayers)return 0;
    const Layer *u=a->layers+i,*v=b->layers+i;
    if(u->count!=v->count)return 0;
    for(unsigned j=0;j<u->count;j++){
        const DrawOp *p=a->ops+u->first+j,*q=b->ops+v->first+j;
        if(__builtin_memcmp(p,q,sizeof *p))return 0;
        if(p->kind<TRACE)continue;
        if(p->kind==IMAGE){
            const GpuImage *m=a->images+p->arg,*n=b->images+q->arg;
            if(m->pixels!=n->pixels||m->pitch!=n->pitch||m->width!=n->width||m->height!=n->height)return 0;
        }else{
            const Plot *s=a->plots+p->arg,*t=b->plots+q->arg;
            if(s->view.x!=t->view.x||s->view.y!=t->view.y||s->view.w!=t->view.w||s->view.h!=t->view.h||
               s->x!=t->x||s->floor!=t->floor||s->shade!=t->shade||
               s->first!=t->first||s->last!=t->last)return 0;
            for(int k=s->first;k<=s->last;k++)if(s->height[k]!=t->height[k])return 0;
        }
    }
    return 1;
}
typedef struct { StripCursor cursor;unsigned count;int all,submit; } FrameWork;
// Only commit the new front list after the last row has been submitted.
static inline int present_continue(FrameWork *f,Layers paint,int sliced){
    if(f->submit){
        if(sliced&&DISPLAY_DUE())return -1;
        f->submit=0;
        int left=graphics.render(&screen,recording,surface->base,surface->dirty,f->count);
        if(left==GPU_FAULT){surface->valid=0;return 0;}
        if(left>=0)f->count=(unsigned)left;
    }
    const SceneList *old=f->all?NULL:canvas_previous();
    if(!compose_slice(&surface->strips,surface->base,paint,old,recording,
                      surface->dirty,f->count,sliced?&f->cursor:NULL))return -1;
    surface->front^=1;surface->valid=1;
    if(surface->scratch){
        surface->scratch=surface->pages[surface->front];
        surface->pages[surface->front]=recording;
        surface->initialized|=1u<<surface->front;
    }
    return 1;
}
// Merge horizontal motion only when the union has no unpainted gap.
static inline unsigned add_damage(unsigned n,Damage r,int paired){
    if(paired){
        Damage *p=surface->dirty+n-1;
        if(p->y==r.y&&p->h==r.h&&p->x<=r.x+r.w&&r.x<=p->x+p->w){
            int end=p->x+p->w>r.x+r.w?p->x+p->w:r.x+r.w;
            if(r.x<p->x)p->x=r.x;
            p->w=end-p->x;
            return n;
        }
    }
    surface->dirty[n]=r;
    return n+1;
}
// Fit each axis in a byte. A conservative bound may include extra pixels.
static unsigned pixel_shift(unsigned extent){
    return extent<=256?0:24-__builtin_clz(extent-1);
}
// Leave the final group unindexed so the pointer can move independently.
static void index_bounds(SceneList *s,const SceneList *same){
    unsigned y=pixel_shift(screen.height),x=pixel_shift(screen.width);
    if(same&&(same->row_shift!=y||same->col_shift!=x))same=NULL;
    s->row_shift=y;s->col_shift=x;
    for(unsigned base=0;base+OP_GROUP<s->used;base+=OP_GROUP){
        if(same){s->bands[base/OP_GROUP]=same->bands[base/OP_GROUP];continue;}
        int top=screen.height-1,end=0,left=screen.width-1,right=0;
        for(unsigned j=0;j<OP_GROUP;j++){
            const DrawOp *op=s->ops+base+j;
            if(left>op->x)left=op->x;
            if(right<op->x+op->w-1)right=op->x+op->w-1;
            if(top>op->y)top=op->y;
            if(end<op->y+op->h-1)end=op->y+op->h-1;
        }
        s->bands[base/OP_GROUP]=(PixelBounds){top<0?0:top>>y,end>=(int)screen.height?255:end>>y,
            left<0?0:left>>x,right>=(int)screen.width?255:right>>x};
    }
}
// Layer zero is the default when no later solid fill hides the rectangle.
static inline int covers_rect(const DrawOp *p,Damage r){
    return p->y<=r.y&&p->y+p->h>=r.y+r.h&&p->x<=r.x&&p->x+p->w>=r.x+r.w;
}
static inline unsigned first_visible(const SceneList *s,Damage r){
    for(uint64_t mask=s->covers;mask;){
        unsigned i=63-__builtin_clzll(mask);
        if(covers_rect(s->ops+s->layers[i].first,r))return i;
        mask^=1ull<<i;
    }
    return 0;
}
static inline int visible_damage(const SceneList *s,unsigned i){
    if(i>=s->nlayers||!s->layers[i].count)return 0;
    return i>=first_visible(s,s->layers[i].bounds);
}
static inline int present_start(FrameWork *f,int all,Layers paint,int sliced){
    if(recording->failed)return 0; // Never submit a partial frame.
    const SceneList *old=canvas_previous();
    unsigned n=0;
    f->all=all||!surface->valid;
    if(surface->scratch){
        if(f->all)surface->initialized=0;
        if(!(surface->initialized&(1u<<(surface->front^1))))f->all=1;
    }
    const SceneList *same=f->all?NULL:old;
    if(f->all)surface->dirty[n++]=(Damage){0,0,screen.width,screen.height};
    else for(unsigned i=0;i<old->nlayers||i<recording->nlayers;i++){
        if(layer_matches(old,recording,i))continue;
        // Hidden changes still need a fresh command index. A moving cover
        // supplies its own damage when it reveals the underlying contents.
        same=NULL;
        int before=visible_damage(old,i);
        if(before)surface->dirty[n++]=old->layers[i].bounds;
        if(visible_damage(recording,i))n=add_damage(n,recording->layers[i].bounds,before);
    }
    index_bounds(recording,same);
    f->count=n;
    f->submit=graphics.render&&n;
    return present_continue(f,paint,sliced);
}
static int present_frame(int all,Layers paint){
    FrameWork f={0};
    return present_start(&f,all,paint,0);
}
#endif
