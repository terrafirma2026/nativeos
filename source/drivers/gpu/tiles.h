// A tile may bypass the rasterizer only if its final visible operation
// covers it completely. Mixed tiles retain the original drawing order.
#pragma once
static inline int overlaps(Damage a,Damage b){
    return a.x<b.x+b.w&&a.y<b.y+b.h&&b.x<a.x+a.w&&b.y<a.y+a.h;
}
static int tile_source(const SceneList *s,Damage tile,const DrawOp **source,unsigned *budget){
    for(unsigned i=s->nlayers;i;){
        const Layer *layer=s->layers+--i;
        if(!layer->count||!overlaps(layer->bounds,tile))continue;
        for(unsigned j=layer->count;j;){
            if(!*budget)return 0;
            --*budget;
            const DrawOp *op=s->ops+layer->first+--j;
            if(!overlaps((Damage){op->x,op->y,op->w,op->h},tile))continue;
            if(op->x>tile.x||op->y>tile.y||
               op->x+op->w<tile.x+tile.w||op->y+op->h<tile.y+tile.h)return 0;
            if(op->kind==IMAGE&&!op->ink){
                const GpuImage *im=s->images+op->arg;
                if(im->width!=op->w||im->height!=op->h)return 0;
            }else if(op->kind!=FILL)return 0;
            *source=op;
            return 1;
        }
    }
    *source=NULL; // Uncovered background, or black without a wallpaper.
    return 1;
}
typedef struct {Damage rect;const DrawOp *op;} GpuTile;
enum { TILE_LIMIT=96 };
static inline Damage tile_clip(const Display *out,Damage r){
    if(r.x<0){r.w+=r.x;r.x=0;}
    if(r.y<0){r.h+=r.y;r.y=0;}
    if(r.x+r.w>(int)out->width)r.w=(int)out->width-r.x;
    if(r.y+r.h>(int)out->height)r.h=(int)out->height-r.y;
    return r;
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
// Each horizontal run is either one hardware fill/copy or one CPU region.
// Nothing is submitted until the plan fits. Bounded even on a busy scene.
static int tile_plan(const SceneList *s,Damage area,Damage *cpu,
                     GpuTile *tiles,unsigned *count){
    unsigned used=0,budget=16384;
    *count=0;
    if(area.w<128||area.h<32||area.w*area.h<16384)return -1;
    for(int y=area.y;y<area.y+area.h;y+=64){
        int h=area.y+area.h-y;
        if(h>64)h=64;
        int last=-1;
        for(int x=area.x;x<area.x+area.w;x+=128){
            int w=area.x+area.w-x;
            Damage r={x,y,w<128?w:128,h};
            const DrawOp *op;
            int solid=tile_source(s,r,&op,&budget);
            if(!budget||DISPLAY_DUE())return -1;
            if(solid){
                if(last==1&&tiles[*count-1].op==op)tiles[*count-1].rect.w+=r.w;
                else{
                    if(*count==TILE_LIMIT)return -1;
                    tiles[(*count)++]=(GpuTile){r,op};
                }
            }else if(!last)cpu[used-1].w+=r.w;
            else{
                if(used==MAX_LAYERS*2)return -1;
                cpu[used++]=r;
            }
            last=solid;
        }
    }
    return *count?(int)used:-1;
}
