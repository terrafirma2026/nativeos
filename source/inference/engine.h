#pragma once
#include "../sdk/inference.h"
#include "../core/host.h"
#include "tile.h"

// One model allocation, including the packed weights and at most two
// alternating banks of activations. Only the foreground mutates the plan.
struct NativeInference {
    InferBatch batch;
    InferLane *lane;
    uint8_t *scratch[2],*out;
    NativeInferred complete;
    void *context;
    unsigned workers,rows,count,index;
    InferLayer layers[];
};
static NativeInference *infer_active;

static void infer_scalar(const InferLayer *l,const uint8_t *a,const int8_t *w,
                         int32_t *sum,unsigned n,uint8_t *out,unsigned count){
    for(;n>=4;n-=4,w+=64,a+=4){
        for(unsigned j=0;j<INFER_COLS;j++){
            const int8_t *b=w+j*4;
            sum[j]+=a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3];
        }
    }
    for(unsigned i=0;i<n;i++){
        for(unsigned j=0;j<INFER_COLS;j++)sum[j]+=a[i]*w[j*4+i];
    }
    if(out)for(unsigned j=0;j<count;j++){
        int32_t v=sum[j];
        int32_t q=(v>>l->shift)+(l->shift?((v>>(l->shift-1))&1):0);
        out[j]=q < -l->output_zero?0:q > 255-l->output_zero?255:q+l->output_zero;
    }
}
#ifdef INFER_X64
#include "../core/cpu/int8_pair.h"
#include "avx2.h"
#include "workers.h"
#endif

// One calculation for admission and placement. Zero signals overflow.
static uint64_t infer_layout(const NativeDense *d,unsigned *stride,unsigned *columns){
    *stride=(d->inputs+3)&~3u;
    *columns=(d->outputs+15)&~15u;
    if(!*stride||!*columns)return 0;
    return (uint64_t)*columns*(*stride+sizeof(int32_t));
}
static int infer_pack(InferLayer *l,const NativeDense *d,int fast){
    for(unsigned j=0;j<d->outputs;j++){
        int64_t bias=d->bias?d->bias[j]:0,negative=0,positive=0;
        const int8_t *w=d->weights+(size_t)j*d->inputs;
        int8_t *dst=l->weights+(j&~15u)*l->stride+4*(j&15);
        for(unsigned k=0;k<d->inputs;k++){
            int x=w[k];
            dst[(k/4)*64+k%4]=x;
            if(x<0)negative+=x;
            else positive+=x;
#ifdef INFER_X64
            if(fast&&(k&1)&&!u8_safe(w[k-1],x,255))fast=0;
#endif
        }
        // Fold the input zero point into the bias. Bound all partial
        // sums too, including the accumulator before its first product.
        bias-=d->input_zero*(positive+negative);
        if(bias+255*negative<INT32_MIN||bias+255*positive>INT32_MAX)return 0;
        l->bias[j]=(int32_t)bias;
    }
    l->kernel=infer_scalar;
#ifdef INFER_X64
    if(fast)l->kernel=infer_avx2;
#else
    (void)fast;
#endif
    return 1;
}

NativeInference *native_infer_prepare(const NativeDense *layers,unsigned count,
                                      unsigned rows,uint64_t workers,int scalar){
    if(!layers||!count||!rows||(workers&1))return NULL;
    unsigned lanes=1;
    int fast=0;
#ifdef INFER_X64
    if(!infer_cpus(workers,&lanes,&fast))return NULL;
#else
    if(workers)return NULL;
#endif
    uint64_t head=(sizeof(NativeInference)+(uint64_t)count*sizeof(InferLayer)+63)&~63ull;
    uint64_t total=head+lanes*sizeof(InferLane);
    uint64_t bank[2]={0,0};
    if(total>UINT32_MAX)return NULL;
    for(unsigned i=0;i<count;i++){
        const NativeDense *d=layers+i;
        if(!d->weights||!d->inputs||!d->outputs||d->shift>31||
           (i&&(layers[i-1].outputs!=d->inputs||layers[i-1].output_zero!=d->input_zero)))
            return NULL;
        uint64_t in=(uint64_t)rows*d->inputs,out=(uint64_t)rows*d->outputs;
        unsigned stride,columns;
        uint64_t bytes=infer_layout(d,&stride,&columns);
        if(!bytes||bytes>UINT32_MAX-total||in>UINT32_MAX||out>UINT32_MAX)return NULL;
        total+=bytes;
        if(i+1<count&&out>bank[i&1])bank[i&1]=out;
    }
    total+=bank[0]+bank[1];
    if(total>UINT32_MAX-4095)return NULL;
    NativeInference *p=native_pages((unsigned)(total+4095)/4096);
    if(!p)return NULL;
    *p=(NativeInference){.rows=rows,.workers=workers?lanes:0,.count=count};
    p->lane=(InferLane *)((uint8_t *)p+head);
#ifdef INFER_X64
    for(unsigned i=0;workers;workers&=workers-1)
        p->lane[i++].worker=__builtin_ctzll(workers);
#endif
    uint8_t *next=(uint8_t *)(p->lane+lanes);
    for(unsigned i=0;i<count;i++){
        const NativeDense *d=layers+i;
        unsigned stride,columns;
        unsigned bytes=infer_layout(d,&stride,&columns);
        InferLayer *l=p->layers+i;
        *l=(InferLayer){.bias=(int32_t *)next,.inputs=d->inputs,.outputs=d->outputs,
            .height=1,.stride=stride,.blocks=columns/INFER_COLS,.shift=d->shift,.output_zero=d->output_zero};
        l->weights=(int8_t *)(l->bias+columns);
        // Full blocks are overwritten. Only the last partial output
        // block needs zeros. Both kernels read exactly the input width.
        if(columns!=d->outputs){
            unsigned first=columns-INFER_COLS;
            __builtin_memset(l->bias+d->outputs,0,(columns-d->outputs)*sizeof(int32_t));
            __builtin_memset(l->weights+first*stride,0,INFER_COLS*stride);
        }
        if(!infer_pack(l,d,fast&&!scalar)){native_release(p);return NULL;}
        l->tiles=l->blocks*rows;
#ifdef INFER_X64
        infer_select_rows(l,rows,lanes);
#endif
        next+=bytes;
    }
    p->scratch[0]=next;
    p->scratch[1]=next+bank[0];
    return p;
}

static int infer_start(NativeInference *p,const uint8_t *src){
    InferBatch *b=&p->batch;
    unsigned i=p->index;
    b->layer=p->layers+i;
    b->src=src;
    b->dst=i+1==p->count?p->out:p->scratch[i&1];
    b->lanes=p->workers?p->workers:1;
    if(b->lanes>b->layer->tiles)b->lanes=b->layer->tiles;
#ifdef INFER_X64
    if(p->workers&&!infer_reserve(p))return 0;
#endif
    b->remaining=b->lanes;
    // Adjacent tiles share output cache lines. Give each worker a single
    // contiguous range, with any extra tiles spread across the first lanes.
    unsigned tiles=b->layer->tiles,span=tiles/b->lanes,extra=tiles%b->lanes,first=0;
    for(unsigned j=0;j<b->lanes;j++){
        InferLane *lane=p->lane+j;
        lane->batch=b;lane->tile=first;lane->k=0;
        first+=span+(j<extra);
        lane->limit=first;
#ifdef NATIVE_INT8
        lane->started=0;
#endif
    }
#ifdef INFER_X64
    if(p->workers)infer_publish(p);
#endif
    return 1;
}

int native_infer_submit(NativeInference *p,const uint8_t *src,size_t n,
                        uint8_t *dst,size_t m,NativeInferred done,void *ctx){
    if(!p||!src||!dst||!done)return INFER_INVALID;
    if(infer_active)return INFER_BUSY;
    size_t in=p->rows*p->layers[0].inputs,out=p->rows*p->layers[p->count-1].outputs;
    uintptr_t a=(uintptr_t)src,b=(uintptr_t)dst;
    if(n<in||m<out||in>UINTPTR_MAX-a||out>UINTPTR_MAX-b||
       (a<b+out&&b<a+in))return INFER_INVALID;
    p->index=0;p->out=dst;p->complete=done;p->context=ctx;
    p->batch.cancel=0;
    if(!infer_start(p,src))return INFER_BUSY;
    infer_active=p;
    return INFER_OK;
}
void native_infer_cancel(NativeInference *p){
    if(p&&infer_active==p)__atomic_store_n(&p->batch.cancel,1,__ATOMIC_RELEASE);
}
int native_infer_release(NativeInference *p){
    if(!p)return INFER_INVALID;
    if(infer_active==p)return INFER_BUSY;
    native_release(p);
    return INFER_OK;
}

static inline int infer_ready(void){
    NativeInference *p=infer_active;
    return p&&(!p->workers||!__atomic_load_n(&p->batch.remaining,__ATOMIC_ACQUIRE));
}
// Called once per eligible foreground turn. A callback may free the model
// or immediately submit another input, so never touch p after delivery.
static void infer_turn(void){
    NativeInference *p=infer_active;
    if(!p->workers&&infer_tile(p->lane))return;
    int status=p->batch.cancel?INFER_CANCELLED:INFER_OK;
    if(status==INFER_OK&&++p->index<p->count){
        if(infer_start(p,p->batch.dst))return;
        status=INFER_BUSY;
    }
    infer_active=NULL;
    p->complete(p->context,status);
}
