#pragma once
// Precompute the two nearest-centre axes and the byte transfer curve.
// The existing worker tile coordinates are row and 16-column block.
enum { IMAGE_SPAN=128 };
typedef struct {
    InferWindow window;
    NativeImage frame;
    uint8_t transfer[256];
    uint32_t axis[];
} InferImage;

static uint8_t image_clip(int v){return v<0?0:v>255?255:v;}
static uint8_t image_luma(unsigned y){return image_clip((298*((int)y-16)+128)>>8);}

static inline unsigned image_sum4(const uint8_t *p,const uint32_t *x,const uint8_t *q){
    return q[p[x[0]]]+q[p[x[1]]]+q[p[x[2]]]+q[p[x[3]]];
}
// Map only the samples a complete 4x4 average needs. Keep per-pixel
// rounding and clipping identical to the ordinary image and pool tiles.
static int image_pool4(InferLane *lane,unsigned row,unsigned col){
    const InferBatch *b=lane->batch;
    const InferImage *g=(const InferImage *)b->layer->window;
    const unsigned width=g->window.out_width;
    unsigned x=col*(IMAGE_SPAN/INFER_COLS),n=width-x;
    if(n>IMAGE_SPAN)n=IMAGE_SPAN;
    const uint32_t *y=g->axis+width+row*4;
    const uint8_t *q=g->transfer,*a=b->src+y[0],*c=b->src+y[1],*d=b->src+y[2],*e=b->src+y[3];
    uint8_t *dst=b->dst+row*(width/4)+x/4;
    const uint32_t *map=g->axis+x;
    for(unsigned i=0;i<n;i+=4){
        const uint32_t *s=map+i;
        dst[i/4]=(image_sum4(a,s,q)+image_sum4(c,s,q)+image_sum4(d,s,q)+image_sum4(e,s,q)+8)>>4;
    }
    return ++lane->tile<lane->limit;
}

// Bind once to a buffered model. Its original layers stay intact for
// direct tensor input and receptive-field calculations.
static inline void image_bind(NativeInference *image,NativeInference *model){
    InferImage *g=(InferImage *)image->layers->window;
    const NativeImage *f=&g->frame;
    const InferWindow *pool=model->layers->window;
    image->out=model->scratch[1];
    if(model->count<2||!pool||pool->run!=infer_luma_pool||pool->kw!=4||pool->kh!=4||
       pool->sx!=4||pool->sy!=4||((pool->width|pool->height)&3)||
       f->format<INFER_NV12_601||g->window.channels!=1||g->window.out_width!=pool->width||
       image->output_bytes!=model->input_bytes)return;
    uint32_t *rows=g->axis+pool->width;
    for(unsigned i=0;i<pool->height;i++){
        unsigned y=rows[i];
        rows[i]=f->format==INFER_NV12_Y_709?(y&~31u)*f->pitch+(y&31)*16:y*f->pitch;
    }
    g->window.run=image_pool4;
    image->layers->tiles/=4;
    image->output_bytes/=16;
    image->out=model->scratch[0];
}

static int image_tile(InferLane *lane,unsigned row,unsigned col){
    InferBatch *b=lane->batch;
    const InferImage *g=(const InferImage *)b->layer->window;
    const NativeImage *f=&g->frame;
    unsigned width=g->window.out_width,c=g->window.channels;
    unsigned x=col*(IMAGE_SPAN/INFER_COLS),y=g->axis[width+row],n=width-x;
    if(n>IMAGE_SPAN)n=IMAGE_SPAN;
    const uint32_t *map=g->axis+x;
    int tiled=f->format==INFER_NV12_Y_709;
    unsigned yoff=tiled?(y&~31u)*f->pitch+(y&31)*16:y*f->pitch;
    const uint8_t *src=b->src+yoff,*q=g->transfer;
    uint8_t *dst=b->dst+(row*width+x)*c;
    if(f->format<=INFER_BGR){
        unsigned red=f->format==INFER_BGR?2:0;
        for(unsigned i=0;i<n;i++,dst+=c){
            const uint8_t *p=src+3*map[i];
            int r=p[red],green=p[1],blue=p[2-red];
            if(c==1)*dst=q[(77*r+150*green+29*blue+128)>>8];
            else {dst[0]=q[r];dst[1]=q[green];dst[2]=q[blue];}
        }
    }else if(c==1){
        // Luma-only models need no chroma fetch or RGB intermediate.
        if(!tiled&&f->crop_width==width){
            src+=map[0];
            for(unsigned i=0;i<n;i++)dst[i]=q[src[i]];
        }else for(unsigned i=0;i<n;i++)dst[i]=q[src[map[i]]];
    }else{
        unsigned vrow=y/2;
        unsigned uvoff=tiled?(vrow&~31u)*f->uv_pitch+(vrow&31)*16:vrow*f->uv_pitch;
        const uint8_t *uv=b->src+f->uv_offset+uvoff;
        int hd=f->format!=INFER_NV12_601;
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
static void image_axis(uint32_t *map,unsigned start,unsigned span,unsigned n){
    for(unsigned i=0;i<n;i++)map[i]=start+(i*span+span/2)/n;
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
    unsigned head=(sizeof(NativeInference)+sizeof(InferLayer)+sizeof(InferImage)+
                   (out.width+out.height)*sizeof(uint32_t)+63)&~63u;
    NativeInference *p=native_pages((head+lanes*sizeof(InferLane)+4095)/4096);
    if(!p)return NULL;
    infer_init(p,head,0,lanes,workers,1,(unsigned)in,bytes);
    InferImage *g=(InferImage *)(p->layers+1);
    unsigned chunks=(out.width+IMAGE_SPAN-1)/IMAGE_SPAN;
    *p->layers=(InferLayer){.window=&g->window,.blocks=chunks,.tiles=chunks*out.height};
    g->window=(InferWindow){.run=image_tile,.channels=out.channels,.out_width=out.width};
    g->frame=f;
    image_axis(g->axis,f.x,f.crop_width,out.width);
    if(f.format==INFER_NV12_Y_709)for(unsigned i=0;i<out.width;i++){
        unsigned x=g->axis[i];
        g->axis[i]=(x>>4)*512+(x&15);
    }
    image_axis(g->axis+out.width,f.y,f.crop_height,out.height);
    for(unsigned i=0;i<256;i++){
        unsigned v=nv&&out.channels==1?image_luma(i):i;
        g->transfer[i]=image_clip(((v*f.gain_q8+128)>>8)+out.zero);
    }
    return p;
}
