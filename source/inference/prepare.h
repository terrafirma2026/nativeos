#pragma once

static unsigned infer_axis(unsigned size,unsigned filter,unsigned step,unsigned lo,unsigned hi){
    uint64_t padded=(uint64_t)size+lo+hi;
    if(!step||lo>=filter||hi>=filter||padded<filter||padded>UINT32_MAX)return 0;
    return ((unsigned)padded-filter)/step+1;
}
static unsigned infer_bytes(NativeShape s){
    uint64_t n=(uint64_t)s.width*s.height;
    if(n>UINT32_MAX||n*s.channels>UINT32_MAX)return 0;
    return n*s.channels;
}

// Normalise a spatial layer to one logical dot or reduction per output.
// Only non-contiguous convolutions require a per-lane patch.
static int infer_shape(const NativeLayer *a,NativeShape *shape,NativeDense *d,InferWindow *g){
    NativeShape in=*shape;
    unsigned op=a->op;
    if(op<INFER_CONV||op>INFER_AVG_POOL)return 0;
    shape->width=infer_axis(in.width,a->width,a->stride_x,a->left,a->right);
    shape->height=infer_axis(in.height,a->height,a->stride_y,a->top,a->bottom);
    unsigned area=(unsigned)a->width*a->height;
    if(!shape->width||!shape->height)return 0;
    *g=(InferWindow){.width=in.width,.height=in.height,.channels=in.channels,
        .out_width=shape->width,.op=op,.kw=a->width,.kh=a->height,
        .sx=a->stride_x,.sy=a->stride_y,.left=a->left,.top=a->top,.zero=in.zero};
    if(op==INFER_CONV){
        if(!a->outputs||(uint64_t)area*in.channels>UINT32_MAX)return 0;
        shape->channels=a->outputs;
        if(area==1&&a->stride_x==1&&a->stride_y==1)g->op=0;
    }else if(a->outputs)return 0;
    if(op==INFER_CONV||op==INFER_DEPTHWISE){
        if(!a->weights||a->shift>31)return 0;
        shape->zero=a->output_zero;
    }else if(a->weights||a->bias||a->shift||a->output_zero||
             (op==INFER_AVG_POOL&&area>INT32_MAX/255))return 0;
    *d=(NativeDense){op==INFER_CONV?area*in.channels:area,shape->channels,
                     a->weights,a->bias,in.zero,shape->zero,a->shift};
    return 1;
}

static NativeInference *infer_prepare(const NativeDense *dense,const NativeLayer *image,
        unsigned count,NativeShape input,NativeShape *output,uint64_t workers,int scalar){
    unsigned lanes=1,in=infer_bytes(input);
    if(!in||!count||(workers&1))return NULL;
    int fast=0;
#ifdef INFER_X64
    if(!infer_cpus(workers,&lanes,&fast))return NULL;
#else
    if(workers)return NULL;
#endif
    fast=fast&&!scalar;
    uint64_t head=sizeof(NativeInference)+(uint64_t)count*sizeof(InferLayer);
    if(image)head+=(uint64_t)count*sizeof(InferWindow);
    head=(head+63)&~63ull;
    uint64_t total=head+lanes*sizeof(InferLane);
    if(total>UINT32_MAX)return NULL;
    unsigned bank[2]={0,0},patch=0;
    NativeInference *p=NULL;
    uint8_t *next=NULL;
    // Size and validate the complete chain before allocating. Repeat the
    // same layout calculation to place the filters in that single array.
    for(unsigned pass=0;pass<2;pass++){
        NativeShape shape=input;
        for(unsigned i=0;i<count;i++){
            NativeDense d;
            InferWindow g={0};
            if(image){
                if(!infer_shape(image+i,&shape,&d,&g))goto fail;
            }else{
                d=dense[i];
                if(!d.weights||d.inputs!=shape.channels||d.input_zero!=shape.zero||d.shift>31)goto fail;
                shape.channels=d.outputs;shape.zero=d.output_zero;
            }
            unsigned out=infer_bytes(shape),columns=0,stride=0;
            uint64_t bytes=d.weights?infer_layout(&d,g.op,&stride,&columns):0;
            if(!out||(d.weights&&!bytes))goto fail;
            if(!pass){
                if(bytes>UINT32_MAX-total)goto fail;
                total+=bytes;
                if(i+1<count&&out>bank[i&1])bank[i&1]=out;
                if(g.op==INFER_CONV&&d.inputs>patch)patch=d.inputs;
                continue;
            }
            InferLayer *l=p->layers+i;
            *l=(InferLayer){.inputs=d.inputs,.outputs=d.outputs,.shift=d.shift,
                .output_zero=d.output_zero,.height=1,.stride=stride,.blocks=(d.outputs-1)/INFER_COLS+1};
            unsigned rows=shape.width*shape.height;
            l->tiles=l->blocks*rows;
            if(g.op){
                l->window=(InferWindow *)(p->layers+count)+i;
                g.run=g.op==INFER_CONV?infer_convolve:infer_channels;
                g.fast=fast;
                *l->window=g;
            }
            if(!d.weights)continue;
            // Pack backwards from the page boundary. Keep the small bias
            // vector after its weights and leave page slack by the scratch banks.
            next-=(unsigned)bytes;
            l->weights=(int8_t *)next;
            l->bias=(int32_t *)(next+bytes)-columns;
            if(columns!=d.outputs){
                __builtin_memset(l->bias+d.outputs,0,(columns-d.outputs)*sizeof(int32_t));
                if(g.op!=INFER_DEPTHWISE)
                    __builtin_memset(l->weights+(columns-INFER_COLS)*stride,0,INFER_COLS*stride);
            }
            if(!infer_pack(l,&d,fast))goto fail;
#ifdef INFER_X64
            if(!g.op)infer_select_rows(l,rows,lanes);
#endif
        }
        if(pass){
            if(output)*output=shape;
            return p;
        }
        if(patch>INFER_STEP)patch=INFER_STEP;
        patch=(patch+63)&~63u;
        total+=(uint64_t)bank[0]+bank[1]+lanes*patch;
        if(total>UINT32_MAX-4095)return NULL;
        p=native_pages((unsigned)(total+4095)/4096);
        if(!p)return NULL;
        *p=(NativeInference){.input_bytes=in,.output_bytes=infer_bytes(shape),
                             .workers=workers?lanes:0,.count=count};
        p->lane=(InferLane *)((uint8_t *)p+head);
        next=(uint8_t *)(p->lane+lanes);
        for(unsigned j=0;j<lanes;j++){
            p->lane[j].patch=next;
            next+=patch;
#ifdef INFER_X64
            if(workers){p->lane[j].worker=__builtin_ctzll(workers);workers&=workers-1;}
#endif
        }
        p->scratch[0]=next;
        p->scratch[1]=next+bank[0];
        next=(uint8_t *)p+((total+4095)&~4095ull);
    }
fail:
    if(p)native_release(p);
    return NULL;
}
NativeInference *native_infer_prepare(const NativeDense *layers,unsigned count,
                                      unsigned rows,uint64_t workers,int scalar){
    if(!layers||!count)return NULL;
    NativeShape input={1,rows,layers->inputs,layers->input_zero};
    return infer_prepare(layers,NULL,count,input,NULL,workers,scalar);
}
NativeInference *native_infer_prepare_2d(const NativeLayer *layers,unsigned count,
                                         NativeShape input,NativeShape *output,
                                         uint64_t workers,int scalar){
    if(!layers||!output)return NULL;
    return infer_prepare(NULL,layers,count,input,output,workers,scalar);
}
