#pragma once
#include <stdint.h>
#include <stddef.h>

// Each worker owns one cache-aligned lane. The foreground changes the
// layer only after all lanes have published their final stores.
enum { INFER_COLS=16, INFER_STEP=1024 };
typedef void (*InferKernel)(const uint8_t *,const int8_t *,int32_t *,unsigned);
typedef struct {
    InferKernel kernel;
    int32_t *bias;
    int8_t *weights;
    unsigned inputs,outputs,blocks,shift;
    int output_zero;
} InferLayer;
typedef struct {
    const InferLayer *layer;
    const uint8_t *src;
    uint8_t *dst;
    unsigned tiles,lanes,cancel,remaining;
} InferBatch;
typedef struct {
    _Alignas(64) int32_t sum[INFER_COLS];
    InferBatch *batch;
    unsigned tile,k;
} InferLane;

// One bounded slice. Weights are packed in groups of four per output.
// No input padding is required, even on the last row.
static inline int infer_tile(InferLane *lane){
    InferBatch *b=lane->batch;
    if(__atomic_load_n(&b->cancel,__ATOMIC_RELAXED))return 0;
    const InferLayer *l=b->layer;
    unsigned row=lane->tile/l->blocks,col=lane->tile%l->blocks*INFER_COLS;
    unsigned k=lane->k,n=l->inputs-k;
    if(!k)__builtin_memcpy(lane->sum,l->bias+col,sizeof lane->sum);
    if(n>INFER_STEP)n=INFER_STEP;
    const uint8_t *a=b->src+(size_t)row*l->inputs+k;
    const int8_t *w=l->weights+(size_t)col*((l->inputs+3)&~3u)+k*INFER_COLS;
    l->kernel(a,w,lane->sum,n);
    lane->k=k+n;
    if(lane->k<l->inputs)return 1;
    uint8_t *out=b->dst+(size_t)row*l->outputs+col;
    unsigned count=l->outputs-col;
    if(count>INFER_COLS)count=INFER_COLS;
    for(unsigned j=0;j<count;j++){
        // Arithmetic shift with nearest rounding, ties toward +infinity.
        int32_t v=lane->sum[j];
        int32_t q=(v>>l->shift)+(l->shift?((v>>(l->shift-1))&1):0);
        out[j]=q < -l->output_zero?0:q > 255-l->output_zero?255:q+l->output_zero;
    }
    lane->k=0;
    if(b->tiles-lane->tile<=b->lanes)return 0;
    lane->tile+=b->lanes;
    return 1;
}
