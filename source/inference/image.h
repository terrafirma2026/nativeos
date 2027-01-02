#pragma once
#include "../drivers/video/layout.h"
// Precompute the two nearest-centre axes and the byte transfer curve.
// The existing worker tile coordinates are row and 16-column block.
enum { IMAGE_SPAN=128 };
typedef struct {
    InferWindow window;
    const uint32_t *chroma;
    unsigned format,contiguous,pooled;
    uint8_t transfer[256];
    uint32_t axis[];
} InferImage;

static uint8_t image_clip(int v){return v<0?0:v>255?255:v;}
static uint8_t image_luma(unsigned y){return image_clip((298*((int)y-16)+128)>>8);}

static inline unsigned image_sum4(const uint8_t *p,const uint32_t *x,const uint8_t *q){
    return q[p[x[0]]]+q[p[x[1]]]+q[p[x[2]]]+q[p[x[3]]];
}
// Bind to a buffered model once. An initial complete 4x4 average can
// write directly into the first layer's bank, leaving tensor runs intact.
static inline void image_bind(NativeInference *image,NativeInference *model){
    InferImage *g=(InferImage *)image->layers->window;
    const InferWindow *p=model->layers->window;
    g->pooled=model->count>1&&p&&p->run==infer_luma_pool&&p->kw==4&&p->kh==4&&
              p->sx==4&&p->sy==4&&!((p->width|p->height)&3)&&g->format>=INFER_NV12_601&&
              g->window.channels==1&&g->window.out_width==p->width&&image->output_bytes==model->input_bytes;
    if(g->pooled){
        image->layers->tiles/=4;
        image->output_bytes/=16;
    }
    image->out=model->scratch[!g->pooled];
}

static int image_tile(InferLane *lane,unsigned row,unsigned col){
    InferBatch *b=lane->batch;
    const InferImage *g=(const InferImage *)b->layer->window;
    unsigned width=g->window.out_width,c=g->window.channels;
    unsigned x=col*(IMAGE_SPAN/INFER_COLS),n=width-x;
    if(n>IMAGE_SPAN)n=IMAGE_SPAN;
    const uint32_t *map=g->axis+x;
    const uint32_t *rows=g->axis+width+(g->pooled?4*row:row);
    const uint8_t *src=b->src+rows[0],*q=g->transfer;
    uint8_t *dst=b->dst;
    if(g->pooled){
        // Expand and clip each sample before averaging, exactly as in
        // the separate mapping and average-pool passes.
        const uint8_t *r1=b->src+rows[1],*r2=b->src+rows[2],*r3=b->src+rows[3];
        dst=b->dst+row*(width/4)+x/4;
        for(unsigned i=0;i<n;i+=4){
            const uint32_t *s=map+i;
            dst[i/4]=(image_sum4(src,s,q)+image_sum4(r1,s,q)+image_sum4(r2,s,q)+image_sum4(r3,s,q)+8)>>4;
        }
        return ++lane->tile<lane->limit;
    }
    dst+=(row*width+x)*c;
    if(g->format<=INFER_BGR){
        unsigned red=g->format==INFER_BGR?2:0;
        for(unsigned i=0;i<n;i++,dst+=c){
            const uint8_t *p=src+3*map[i];
            int r=p[red],green=p[1],blue=p[2-red];
            if(c==1)*dst=q[(77*r+150*green+29*blue+128)>>8];
            else {dst[0]=q[r];dst[1]=q[green];dst[2]=q[blue];}
        }
    }else if(c==1){
        // Luma-only models need no chroma fetch or RGB intermediate.
        if(g->contiguous){
            src+=map[0];
            for(unsigned i=0;i<n;i++)dst[i]=q[src[i]];
        }else for(unsigned i=0;i<n;i++)dst[i]=q[src[map[i]]];
    }else{
        const uint8_t *uv=b->src+g->chroma[row];
        int hd=g->format!=INFER_NV12_601;
        for(unsigned i=0;i<n;i++,dst+=3){
            unsigned j=map[i];
            int l=298*(src[j]-16)+128,u=uv[j&~1u]-128,v=uv[j|1u]-128;
            dst[0]=q[image_clip((l+(hd?459:409)*v)>>8)];
            dst[1]=q[image_clip((l-(hd?55:100)*u-(hd?136:208)*v)>>8)];
            dst[2]=q[image_clip((l+(hd?541:516)*u)>>8)];
        }
    }
    return ++lane->tile<lane->limit;
}
static unsigned image_sample(unsigned start,unsigned span,unsigned i,unsigned n){
    return start+(i*span+span/2)/n;
}
NativeInference *native_image_prepare(NativeImage f,NativeShape out,uint64_t workers,int scalar){
    int fast;
    unsigned lanes=infer_lanes(workers,scalar,&fast),bytes=infer_bytes(out);
    if(!lanes||!bytes||out.width>65535||out.height>65535||
       (out.channels!=1&&out.channels!=3)||!f.gain_q8||
       !f.crop_width||!f.crop_height||f.x+f.crop_width>f.width||f.y+f.crop_height>f.height||
       f.format<INFER_RGB||f.format>INFER_NV12_Y_709)return NULL;
    int nv=f.format>=INFER_NV12_601;
    unsigned line=f.width*(nv?1u:3u);
    uint64_t in=(uint64_t)(f.height-1)*f.pitch+line;
    if(f.pitch<line)return NULL;
    if(f.format==INFER_NV12_Y_709){
        if((f.pitch&127)||f.pitch!=f.uv_pitch||(f.uv_offset&4095)||
           f.uv_offset<(uint64_t)((f.height+31)&~31u)*f.pitch)return NULL;
        in=f.uv_offset+(uint64_t)(((f.height+1)/2+31)&~31u)*f.uv_pitch;
    }else if(nv){
        unsigned chroma=(f.width+1u)&~1u;
        if(f.uv_offset<in||f.uv_pitch<chroma)return NULL;
        in=f.uv_offset+(uint64_t)((f.height-1)/2)*f.uv_pitch+chroma;
    }
    if(in>UINT32_MAX)return NULL;
    int chroma=nv&&out.channels==3,tiled=f.format==INFER_NV12_Y_709;
    unsigned head=(sizeof(NativeInference)+sizeof(InferLayer)+sizeof(InferImage)+
                   (out.width+out.height*(1+chroma))*sizeof(uint32_t)+63)&~63u;
    NativeInference *p=native_pages((head+lanes*sizeof(InferLane)+4095)/4096);
    if(!p)return NULL;
    infer_init(p,head,0,lanes,workers,1,(unsigned)in,bytes);
    InferImage *g=(InferImage *)(p->layers+1);
    unsigned chunks=(out.width+IMAGE_SPAN-1)/IMAGE_SPAN;
    *p->layers=(InferLayer){.window=&g->window,.blocks=chunks,.tiles=chunks*out.height};
    g->window=(InferWindow){.run=image_tile,.channels=out.channels,.out_width=out.width};
    g->format=f.format;
    g->contiguous=!tiled&&f.crop_width==out.width;
    g->pooled=0;
    uint32_t *rows=g->axis+out.width,*uv=rows+out.height;
    g->chroma=chroma?uv:NULL;
    for(unsigned i=0;i<out.width;i++){
        unsigned x=image_sample(f.x,f.crop_width,i,out.width);
        g->axis[i]=tiled?video_y_offset(0,x,0):x;
    }
    for(unsigned i=0;i<out.height;i++){
        unsigned y=image_sample(f.y,f.crop_height,i,out.height);
        rows[i]=tiled?video_y_offset(f.pitch,0,y):y*f.pitch;
        if(chroma)uv[i]=f.uv_offset+(tiled?video_y_offset(f.uv_pitch,0,y/2):y/2*f.uv_pitch);
    }
    for(unsigned i=0;i<256;i++){
        unsigned v=nv&&out.channels==1?image_luma(i):i;
        g->transfer[i]=image_clip(((v*f.gain_q8+128)>>8)+out.zero);
    }
    return p;
}
