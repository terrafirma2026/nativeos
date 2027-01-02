#pragma once
// Unsigned coordinates below the top or left edge wrap out of range.
// Preparation checks padded dimensions and tensor products before use.
static inline const uint8_t *infer_pixel(const InferWindow *g,const uint8_t *src,
                                         unsigned x,unsigned y){
    if(x>=g->width||y>=g->height)return NULL;
    return src+(y*g->width+x)*g->channels;
}
static inline int infer_advance(InferLane *lane,unsigned end,unsigned total){
    if(end<total){lane->k=end;return 1;}
    lane->k=0;
    return ++lane->tile<lane->limit;
}

// For complete windows, walk rows directly. No tap divides, clipped runs
// or temporary channel sums. Group up to one tile's worth of luma samples.
static inline unsigned infer_mean(const uint8_t *src,unsigned pitch,unsigned w,unsigned h,unsigned area){
    unsigned sum=area/2;
    for(unsigned j=0;j<h;j++)for(unsigned k=0;k<w;k++)sum+=src[j*pitch+k];
    return sum/area;
}
static int infer_luma_pool(InferLane *lane,unsigned row,unsigned block){
    const InferBatch *b=lane->batch;
    const InferLayer *l=b->layer;
    const InferWindow *g=l->window;
    unsigned x=block/INFER_COLS*l->height,n=g->out_width-x;
    if(n>l->height)n=l->height;
    uint8_t *out=b->dst+row*g->out_width+x;
    const uint8_t *src=b->src+row*g->sy*g->width+x*g->sx;
    if(g->kw==5&&g->kh==5)
        for(unsigned i=0;i<n;i++)out[i]=infer_mean(src+i*g->sx,g->width,5,5,25);
    else
        for(unsigned i=0;i<n;i++)out[i]=infer_mean(src+i*g->sx,g->width,g->kw,g->kh,l->inputs);
    return ++lane->tile<lane->limit;
}
#ifdef INFER_X64
// Four complete 5x5 luma windows reuse one packed weight block. Pad the
// activations locally so the existing four-row dot reads whole dwords.
static int infer_luma_quad(InferLane *lane,unsigned group,unsigned col){
    const InferBatch *b=lane->batch;
    const InferLayer *l=b->layer;
    const InferWindow *g=l->window;
    unsigned pixel=group*4;
    const uint8_t *src=b->src+pixel/g->out_width*g->sy*g->width+pixel%g->out_width*g->sx;
    uint8_t a[4*28];
    for(unsigned i=0;i<4;i++){
        uint8_t *row=a+28*i;
        __builtin_memset(row+24,0,4);
        for(unsigned j=0;j<5;j++)__builtin_memcpy(row+5*j,src+i*g->sx+j*g->width,5);
    }
    l->kernel(l,a,l->weights+col*28,l->bias+col,28,b->dst+pixel*l->outputs+col,INFER_COLS);
    return ++lane->tile<lane->limit;
}
#endif
// Stream one flattened kernel slice into the existing packed dense dot.
// Consecutive output blocks for the same pixel share a complete patch.
static int infer_convolve(InferLane *lane,unsigned pixel,unsigned col){
    const InferBatch *b=lane->batch;
    const InferLayer *l=b->layer;
    const InferWindow *g=l->window;
    unsigned k=lane->k,n=l->inputs-k;
    if(n>INFER_STEP)n=INFER_STEP;
    if(k||l->inputs>INFER_STEP||!col||!lane->valid){
        unsigned x=pixel%g->out_width*g->sx,y=pixel/g->out_width*g->sy-g->top;
        if(g->whole){
            const uint8_t *src=b->src+(y*g->width+x)*g->channels;
            unsigned len=g->kw*g->channels;
            for(unsigned i=0;i<g->kh;i++)
                __builtin_memcpy(lane->patch+i*len,src+i*g->width*g->channels,len);
        }else{
            unsigned tap=k/g->channels,skip=k%g->channels;
            for(unsigned i=0;i<n;){
                // Combine adjacent pixels without crossing an image or filter edge.
                unsigned dx=tap%g->kw,ix=x+dx,iy=y+tap/g->kw,pixels=g->kw-dx;
                if(ix<g->left)pixels=g->left-ix;
                else if(ix<g->left+g->width&&pixels>g->left+g->width-ix)
                    pixels=g->left+g->width-ix;
                unsigned take=pixels*g->channels-skip;
                if(take>n-i)take=n-i;
                const uint8_t *a=infer_pixel(g,b->src,ix-g->left,iy);
                if(a)__builtin_memcpy(lane->patch+i,a+skip,take);
                else __builtin_memset(lane->patch+i,g->zero,take);
                i+=take;tap+=pixels;skip=0;
            }
        }
        lane->valid=1;
    }
    if(!k)__builtin_memcpy(lane->sum,l->bias+col,sizeof lane->sum);
    unsigned count=l->outputs-col;
    uint8_t *out=k+n==l->inputs?b->dst+pixel*l->outputs+col:NULL;
    l->kernel(l,lane->patch,l->weights+col*l->stride+k*INFER_COLS,
              lane->sum,n,out,count<INFER_COLS?count:INFER_COLS);
    return infer_advance(lane,k+n,l->inputs);
}

// Depthwise and pooling share the same clipped window and channel layout.
// Zero padding contributes nothing to a centred dot. Pooling counts only
// real pixels. Never read beyond a partial block at the end of a pixel.
static int infer_channels(InferLane *lane,unsigned pixel,unsigned col){
    const InferBatch *b=lane->batch;
    const InferLayer *l=b->layer;
    const InferWindow *g=l->window;
    unsigned x=pixel%g->out_width*g->sx,y=pixel/g->out_width*g->sy-g->top;
    unsigned count=l->outputs-col,k=lane->k,end=l->inputs;
    int depth=g->op==INFER_DEPTHWISE;
    if(count>INFER_COLS)count=INFER_COLS;
    if(!k){
        lane->valid=0;
        if(depth)__builtin_memcpy(lane->sum,l->bias+col,sizeof lane->sum);
        else __builtin_memset(lane->sum,0,sizeof lane->sum);
    }
    if(end-k>INFER_STEP)end=k+INFER_STEP;
    while(k<end){
        unsigned dx=k%g->kw,iy=y+k/g->kw,ix=x+dx,n=g->kw-dx;
        if(n>end-k)n=end-k;
        unsigned first=ix<g->left?g->left-ix:0;
        ix=ix+first-g->left;
        if(iy<g->height&&ix<g->width&&first<n){
            unsigned len=n-first;
            if(len>g->width-ix)len=g->width-ix;
            const uint8_t *a=b->src+(iy*g->width+ix)*g->channels+col;
            const int8_t *w=depth?l->weights+(k+first)*l->stride+col:NULL;
            lane->valid+=len;
#ifdef INFER_X64
            if(g->fast&&count==INFER_COLS)infer_channel_row(l,a,w,lane->sum,len);
            else
#endif
            for(unsigned i=0;i<len;i++)for(unsigned j=0;j<count;j++){
                int v=a[i*g->channels+j];
                if(depth)lane->sum[j]+=(v-(int)g->zero)*w[i*l->stride+j];
                else if(g->op==INFER_MAX_POOL){
                    if(v>lane->sum[j])lane->sum[j]=v;
                }else lane->sum[j]+=v;
            }
        }
        k+=n;
    }
    if(end==l->inputs){
        uint8_t *out=b->dst+pixel*l->outputs+col;
        for(unsigned j=0;j<count;j++){
            int32_t v=lane->sum[j];
            if(depth)out[j]=infer_quantise(l,v);
            else if(g->op==INFER_AVG_POOL)out[j]=((unsigned)v+lane->valid/2)/lane->valid;
            else out[j]=(uint8_t)v;
        }
    }
    return infer_advance(lane,end,l->inputs);
}
