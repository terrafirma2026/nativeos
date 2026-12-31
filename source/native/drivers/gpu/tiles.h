// A tile may bypass the rasterizer only if its final visible operation
// covers it completely. Mixed tiles retain the original drawing order.
#pragma once
static inline int overlaps(Damage a,Damage b){
    return a.x<b.x+b.w&&a.y<b.y+b.h&&b.x<a.x+a.w&&b.y<a.y+a.h;
}
static int tile_fill(const SceneList *s,Damage tile,int wallpaper,unsigned *ink,unsigned *budget){
    for(unsigned i=s->nlayers;i;){
        const Layer *layer=s->layers+--i;
        if(!layer->count||!overlaps(layer->bounds,tile))continue;
        for(unsigned j=layer->count;j;){
            if(!*budget)return 0;
            --*budget;
            const DrawOp *op=s->ops+layer->first+--j;
            if(!overlaps((Damage){op->x,op->y,op->w,op->h},tile))continue;
            if(op->kind!=FILL||op->x>tile.x||op->y>tile.y||
               op->x+op->w<tile.x+tile.w||op->y+op->h<tile.y+tile.h)return 0;
            *ink=op->ink;
            return 1;
        }
    }
    *ink=0;
    return !wallpaper;
}
// Each horizontal run is either one hardware fill or one CPU region.
// Nothing is submitted until the plan fits. Bounded even on a busy scene.
typedef struct {Damage rect;uint32_t ink;} GpuFill;
enum { FILL_LIMIT=96 };
static int tile_plan(const SceneList *s,Damage area,int wallpaper,Damage *cpu,
                     GpuFill *fills,unsigned *count){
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
            unsigned color;
            int solid=tile_fill(s,r,wallpaper,&color,&budget);
            if(!budget||DISPLAY_DUE())return -1;
            if(solid){
                if(last==1&&fills[*count-1].ink==color)fills[*count-1].rect.w+=r.w;
                else{
                    if(*count==FILL_LIMIT)return -1;
                    fills[(*count)++]=(GpuFill){r,color};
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
