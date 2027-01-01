// A tile may bypass the rasterizer only if its final visible operation
// covers it completely. Mixed tiles retain the original drawing order.
#pragma once
static inline int overlaps(Damage a,Damage b){
    return a.x<b.x+b.w&&a.y<b.y+b.h&&b.x<a.x+a.w&&b.y<a.y+a.h;
}
// Visit visible candidates front to back. Backends that recognise a
// composite use the same layer culling and frame budget as opaque tiles.
typedef struct {unsigned layer,left;} TileCursor;
static inline const DrawOp *tile_next(const SceneList *s,Damage r,TileCursor *c,unsigned *budget){
    while(c->layer){
        const Layer *l=s->layers+c->layer-1;
        if(!c->left){
            if(!l->count||!overlaps(l->bounds,r)){c->layer--;continue;}
            c->left=l->count;
        }
        if(!*budget)return NULL;
        --*budget;
        const DrawOp *op=s->ops+l->first+--c->left;
        if(!c->left)c->layer--;
        if(overlaps((Damage){op->x,op->y,op->w,op->h},r))return op;
    }
    return NULL;
}
static inline int tile_covered(Damage r,const DrawOp *op){
    return op->x<=r.x&&op->y<=r.y&&op->x+op->w>=r.x+r.w&&op->y+op->h>=r.y+r.h;
}
static int tile_source(const SceneList *s,Damage tile,const DrawOp **source,unsigned *budget){
    TileCursor c={s->nlayers,0};
    const DrawOp *op=tile_next(s,tile,&c,budget);
    if(!op){*source=NULL;return *budget!=0;}
    if(!tile_covered(tile,op))return 0;
    if(op->kind==IMAGE&&!op->ink){
        const GpuImage *im=s->images+op->arg;
        if(im->width!=op->w||im->height!=op->h)return 0;
    }else if(op->kind!=FILL)return 0;
    *source=op;
    return 1;
}
typedef struct {Damage rect;const DrawOp *op;} GpuTile;
enum { TILE_LIMIT=96 };
typedef struct {
    GpuTile tiles[TILE_LIMIT];
    Damage cpu[MAX_LAYERS*2];
    unsigned count,left,budget;
} TilePlan;
static inline Damage tile_intersect(Damage r,unsigned x,unsigned y,const Display *out){
    int64_t l=r.x,t=r.y,h=t+r.h,w=l+r.w;
    if(l<x)l=x;
    if(t<y)t=y;
    if(w>x+out->width)w=x+out->width;
    if(h>y+out->height)h=y+out->height;
    if(l>=w||t>=h)return (Damage){0};
    return (Damage){l,t,w-l,h-t};
}
static inline int tile_cpu(TilePlan *p,Damage r){
    if(p->left==MAX_LAYERS*2)return 0;
    p->cpu[p->left++]=r;
    return 1;
}
// The compositor's original damage remains intact until DMA has retired.
static inline int tile_commit(const TilePlan *p,Damage *damage){
    for(unsigned i=0;i<p->left;i++)damage[i]=p->cpu[i];
    return p->left;
}
// Pitched source for a 1:1 image or a tightly packed background.
// A null source denotes a constant fill. Offsets use the original bounds.
static inline const uint32_t *tile_pixels(const GpuTile *tile,const SceneList *scene,
                                          const uint32_t *base,unsigned width,unsigned *pitch){
    const DrawOp *op=tile->op;
    Damage r=tile->rect;
    if(!op){
        *pitch=width;
        return base?base+(size_t)r.y*width+r.x:NULL;
    }
    if(op->kind==FILL)return NULL;
    const GpuImage *im=scene->images+op->arg;
    *pitch=im->pitch;
    return im->pixels+(size_t)(r.y-op->y)*im->pitch+(r.x-op->x);
}
// Adjacent runs can join only when the same operation supplies every pixel.
static int tile_append(TilePlan *p,Damage r,const DrawOp *op){
    if(p->count){
        GpuTile *prev=p->tiles+p->count-1;
        Damage *a=&prev->rect;
        if(prev->op==op&&a->x==r.x&&a->w==r.w&&a->y+a->h==r.y){
            a->h+=r.h;
            return 1;
        }
    }
    if(p->count==TILE_LIMIT)return 0;
    p->tiles[p->count++]=(GpuTile){r,op};
    return 1;
}
// Mixed areas use horizontal runs. Classify each tile once and keep
// touching software tiles together even when different operations overlap.
static int tile_row(TilePlan *p,const SceneList *s,Damage row,unsigned *budget){
    const DrawOp *source=NULL;
    // A small overlay should only subdivide the rows it touches.
    if(row.w>=256&&tile_source(s,row,&source,budget))
        return !DISPLAY_DUE()&&tile_append(p,row,source);
    int hardware=-1;
    Damage run=row;
    for(int x=row.x;x<row.x+row.w;x+=128){
        int w=row.x+row.w-x;
        Damage r={x,row.y,w<128?w:128,row.h};
        const DrawOp *op=NULL;
        int solid=tile_source(s,r,&op,budget);
        if(!*budget||DISPLAY_DUE())return 0;
        if(hardware==solid&&source==op){run.w+=r.w;continue;}
        if(hardware>=0&&!(hardware?tile_append(p,run,source):tile_cpu(p,run)))return 0;
        run=r;source=op;hardware=solid;
    }
    return hardware?tile_append(p,run,source):tile_cpu(p,run);
}
// Share one inspection budget and one command list across all changed layers.
static int tile_classify(TilePlan *p,const SceneList *s,const Display *out,const Damage *damage,unsigned n){
    p->budget=16384;
    p->left=p->count=0;
    for(unsigned i=0;i<n;i++){
        Damage area=tile_intersect(damage[i],0,0,out);
        if(!area.w)continue;
        if(area.w<128||area.h<32||area.w*area.h<16384){
            if(!tile_cpu(p,area))return 0;
            continue;
        }
        if(DISPLAY_DUE())return 0;
        // Common case: a single opaque operation covers this entire update.
        const DrawOp *op;
        if(tile_source(s,area,&op,&p->budget)){
            if(!tile_append(p,area,op))return 0;
            continue;
        }
        for(int y=area.y;y<area.y+area.h;y+=64){
            int h=area.y+area.h-y;
            Damage row={area.x,y,area.w,h>64?64:h};
            if(!tile_row(p,s,row,&p->budget))return 0;
        }
    }
    return 1;
}
static inline int tile_plan(TilePlan *p,const SceneList *s,const Display *out,const Damage *damage,unsigned n){
    return tile_classify(p,s,out,damage,n)&&p->count;
}
