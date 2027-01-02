#pragma once
// NIM1 is a sequence of little-endian records. No C layout or alignment
// assumptions about the file. Every target uses little-endian INT32.
typedef struct {
    const NativeDense *dense;
    const NativeLayer *image;
    const uint8_t *data;
    unsigned left,limit;
    int buffered;
    void (*turn)(void);
} InferSource;
static unsigned infer_u16(const uint8_t *p){return p[0]|p[1]<<8;}
static unsigned infer_u32(const uint8_t *p){return infer_u16(p)|(infer_u16(p+2)<<16);}

static int infer_next(InferSource *f,NativeShape *shape,NativeDense *d,
                      InferWindow *g,const uint8_t **bias){
    if(f->dense){
        *d=*f->dense++;
        if(!d->weights||d->inputs!=shape->channels||d->input_zero!=shape->zero||d->shift>31)return 0;
        shape->channels=d->outputs;shape->zero=d->output_zero;
        return 1;
    }
    if(f->image)return infer_shape(f->image++,shape,d,g);
    const uint8_t *p=f->data;
    if(f->left<24||p[3]>1)return 0;
    int weighted=p[0]==INFER_CONV||p[0]==INFER_DEPTHWISE;
    if(!weighted&&p[3])return 0;
    NativeLayer a={.op=p[0],.shift=p[1],.output_zero=p[2],.outputs=infer_u32(p+4),
        .width=infer_u16(p+8),.height=infer_u16(p+10),
        .stride_x=infer_u16(p+12),.stride_y=infer_u16(p+14),
        .left=infer_u16(p+16),.top=infer_u16(p+18),
        .right=infer_u16(p+20),.bottom=infer_u16(p+22)};
    f->data+=24;f->left-=24;
    if(p[3]){
        unsigned channels=a.op==INFER_CONV?a.outputs:shape->channels;
        if(channels>f->left/4)return 0;
        *bias=f->data;f->data+=channels*4;f->left-=channels*4;
    }
    if(weighted)a.weights=(const int8_t *)f->data;
    if(!infer_shape(&a,shape,d,g))return 0;
    if(weighted){
        uint64_t bytes=(uint64_t)d->inputs*d->outputs;
        if(bytes>f->left)return 0;
        f->data+=bytes;f->left-=(unsigned)bytes;
    }
    return 1;
}
