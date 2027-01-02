#pragma once
#include <stdint.h>
#include <stddef.h>

// Each worker owns one cache-aligned lane. The foreground changes the
// layer only after all lanes have published their final stores.
enum { INFER_COLS=16, INFER_STEP=1024 };
typedef struct InferLayer {
    void (*kernel)(const struct InferLayer *,const uint8_t *,const int8_t *,
                   int32_t *,unsigned,uint8_t *,unsigned);
    int32_t *bias;
    int8_t *weights;
    unsigned inputs,outputs,blocks,shift,stride,tiles,height,band_shift;
    int output_zero;
} InferLayer;
typedef struct {
    const InferLayer *layer;
    const uint8_t *src;
    uint8_t *dst;
    unsigned lanes,cancel,remaining;
} InferBatch;
typedef struct {
    _Alignas(64) int32_t sum[INFER_COLS];
    InferBatch *batch;
    unsigned tile,limit,k,worker;
#ifdef NATIVE_INT8
    uint64_t started,finished;
#endif
} InferLane;

// One bounded slice. Weights are packed in groups of four per output.
// No input padding is required, even on the last row.
static inline int infer_tile(InferLane *lane){
    InferBatch *b=lane->batch;
    if(__atomic_load_n(&b->cancel,__ATOMIC_RELAXED))return 0;
    const InferLayer *l=b->layer;
    // Walk down a short band before changing weights. A zero shift
    // reduces this to the ordinary row-major order for single-row tiles.
    unsigned shift=l->band_shift,block=lane->tile>>shift;
    unsigned row=((block/l->blocks<<shift)+(lane->tile&((1u<<shift)-1)))*l->height;
    unsigned col=block%l->blocks*INFER_COLS;
    unsigned k=lane->k,n=l->inputs-k;
    int32_t *sum=lane->sum;
    // Multi-row kernels consume the bias directly and always finish in one tile.
    if(l->height>1)sum=l->bias+col;
    else if(!k)__builtin_memcpy(sum,l->bias+col,sizeof lane->sum);
    if(n>INFER_STEP)n=INFER_STEP;
    const uint8_t *a=b->src+row*l->inputs+k;
    const int8_t *w=l->weights+col*l->stride+k*INFER_COLS;
    unsigned count=l->outputs-col;
    if(count>INFER_COLS)count=INFER_COLS;
    uint8_t *out=k+n==l->inputs?b->dst+row*l->outputs+col:NULL;
    l->kernel(l,a,w,sum,n,out,count);
    if(!out){lane->k+=n;return 1;}
    lane->k=0;
    return ++lane->tile<lane->limit;
}
