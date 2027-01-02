#pragma once
#include <stdint.h>
#include <stddef.h>

// Each worker owns one cache-aligned lane. The foreground changes the
// layer only after all lanes have published their final stores.
enum { INFER_COLS=16, INFER_STEP=1024 };
typedef struct InferLane InferLane;
typedef struct {
    int (*run)(InferLane *,unsigned pixel,unsigned channel);
    unsigned width,height,channels,out_width;
    unsigned op,kw,kh,sx,sy,left,top,zero;
    int fast,whole;
} InferWindow;
typedef struct InferLayer {
    void (*kernel)(const struct InferLayer *,const uint8_t *,const int8_t *,
                   int32_t *,unsigned,uint8_t *,unsigned);
    int32_t *bias;
    int8_t *weights;
    unsigned inputs,outputs,blocks,shift,stride,tiles,height,band_shift;
    int output_zero;
    InferWindow *window;
} InferLayer;
typedef struct {
    const InferLayer *layer;
    const uint8_t *src;
    uint8_t *dst;
    unsigned lanes,cancel,remaining;
} InferBatch;
struct InferLane {
    _Alignas(64) int32_t sum[INFER_COLS];
    InferBatch *batch;
    unsigned tile,limit,k,worker,valid;
    uint8_t *patch;
#ifdef NATIVE_INT8
    uint64_t started,finished;
#endif
};

// One bounded slice. Weights are packed in groups of four per output.
// No input padding is required, even on the last row.
static inline int infer_tile(InferLane *lane){
    InferBatch *b=lane->batch;
    if(__atomic_load_n(&b->cancel,__ATOMIC_RELAXED))return 0;
    const InferLayer *l=b->layer;
    if(l->window){
        if(l->blocks==1)return l->window->run(lane,lane->tile,0);
        return l->window->run(lane,lane->tile/l->blocks,lane->tile%l->blocks*INFER_COLS);
    }
    // A single row group needs no division. Otherwise walk down a
    // short band before changing the packed weight block.
    unsigned row=0,col=lane->tile*INFER_COLS;
    if(l->tiles!=l->blocks){
        unsigned shift=l->band_shift,block=lane->tile>>shift;
        row=((block/l->blocks<<shift)+(lane->tile&((1u<<shift)-1)))*l->height;
        col=block%l->blocks*INFER_COLS;
    }
    // Preparation guarantees full columns and a complete dot for row groups.
    const uint8_t *src=b->src+row*l->inputs;
    const int8_t *weights=l->weights+col*l->stride;
    uint8_t *dst=b->dst+row*l->outputs+col;
    if(l->height>1){
        l->kernel(l,src,weights,l->bias+col,l->inputs,dst,INFER_COLS);
        return ++lane->tile<lane->limit;
    }
    unsigned k=lane->k,n=l->inputs-k;
    if(!k)__builtin_memcpy(lane->sum,l->bias+col,sizeof lane->sum);
    if(n>INFER_STEP)n=INFER_STEP;
    unsigned count=l->outputs-col;
    if(count>INFER_COLS)count=INFER_COLS;
    uint8_t *out=k+n==l->inputs?dst:NULL;
    l->kernel(l,src+k,weights+k*INFER_COLS,lane->sum,n,out,count);
    if(!out){lane->k+=n;return 1;}
    lane->k=0;
    return ++lane->tile<lane->limit;
}
