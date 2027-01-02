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

// One calculation for admission and placement. Zero signals overflow.
static uint64_t infer_layout(const NativeDense *d,unsigned op,unsigned *stride,unsigned *columns){
    *columns=(d->outputs+15)&~15u;
    if(!*columns)return 0;
    if(op==INFER_DEPTHWISE){
        // Only the bias and the next layer need alignment. Do not pad
        // every depthwise tap to 16 channels for a narrow input.
        *stride=d->outputs;
        return (uint64_t)*columns*sizeof(int32_t)+(((uint64_t)*stride*d->inputs+63)&~63ull);
    }
    *stride=(d->inputs+3)&~3u;
    if(!*stride)return 0;
    return (uint64_t)*columns*((uint64_t)*stride+sizeof(int32_t));
}
static int infer_pack(InferLayer *l,const NativeDense *d,int fast,const uint8_t *bias_bytes,
                      void (*turn)(void)){
    int depth=l->window&&l->window->op==INFER_DEPTHWISE;
    if(!bias_bytes)bias_bytes=(const uint8_t *)d->bias;
    unsigned budget=32768;
    for(unsigned j=0;j<d->outputs;j++){
        int32_t initial=0;
        if(bias_bytes)__builtin_memcpy(&initial,bias_bytes+4*j,4);
        int64_t bias=initial,negative=0,positive=0;
        const int8_t *w=d->weights+(size_t)j*d->inputs;
        int8_t *dst=l->weights+(depth?j:(j&~15u)*l->stride+4*(j&15));
        for(unsigned k=0;k<d->inputs;){
            unsigned n=d->inputs-k;
            if(turn&&n>budget)n=budget&~3u;
            unsigned end=k+n;
            // Dense blocks store four coefficients per column. Check both
            // adjacent pairs while the four coefficients are in registers.
            if(!depth)for(;end-k>=4;k+=4){
                __builtin_memcpy(dst+(k/4)*64,w+k,4);
                for(unsigned i=0;i<4;i++){
                    int x=w[k+i];
                    if(x<0)negative+=x;
                    else positive+=x;
                }
#ifdef INFER_X64
                fast&=u8_safe(w[k],w[k+1],255)&u8_safe(w[k+2],w[k+3],255);
#endif
            }
            for(;k<end;k++){
                int x=w[k];
                dst[depth?k*l->stride:(k/4)*64+k%4]=x;
                if(x<0)negative+=x;
                else positive+=x;
#ifdef INFER_X64
                if(!depth&&(k&1))fast&=u8_safe(w[k-1],x,255);
#endif
            }
            if(turn&&(budget-=n)<4){turn();budget=32768;}
        }
        // The same extrema bound centred and folded accumulators.
        // Depthwise subtracts the offset before each multiplication.
        if(depth)l->bias[j]=(int32_t)bias;
        bias-=d->input_zero*(positive+negative);
        if(bias+255*negative<INT32_MIN||bias+255*positive>INT32_MAX)return 0;
        if(!depth)l->bias[j]=(int32_t)bias;
    }
    if(depth)return 1;
    l->kernel=infer_scalar;
#ifdef INFER_X64
    if(fast)l->kernel=infer_avx2;
#else
    (void)fast;
#endif
    return 1;
}

#include "model.h"
static unsigned infer_lanes(uint64_t workers,int scalar,int *fast){
    unsigned lanes=1;
    *fast=0;
#ifdef INFER_X64
    if((workers&1)||!infer_cpus(workers,&lanes,fast))return 0;
    *fast&=!scalar;
#else
    if(workers)return 0;
    (void)scalar;
#endif
    return lanes;
}

static uint8_t *infer_init(NativeInference *p,unsigned head,unsigned patch,unsigned lanes,
                           uint64_t workers,unsigned count,unsigned in,unsigned out){
    *p=(NativeInference){.input_bytes=in,.output_bytes=out,
                         .workers=workers?lanes:0,.count=count};
    p->lane=(InferLane *)((uint8_t *)p+head);
    uint8_t *next=(uint8_t *)(p->lane+lanes);
    for(unsigned j=0;j<lanes;j++){
        p->lane[j].patch=next;
        next+=patch;
#ifdef INFER_X64
        if(workers){p->lane[j].worker=__builtin_ctzll(workers);workers&=workers-1;}
#endif
    }
    return next;
}
static NativeInference *infer_prepare(InferSource source,NativeModelInfo *info,
                                      uint64_t workers,int scalar){
    int fast;
    unsigned count=info->layers,in=infer_bytes(info->input),lanes=infer_lanes(workers,scalar,&fast);
    if(!in||!count||!lanes)return NULL;
    uint64_t head=sizeof(NativeInference)+(uint64_t)count*sizeof(InferLayer);
    if(head>source.limit)return NULL;
    uint64_t packed=0;
    InferWindow *window=NULL;
    unsigned bank[2]={0,0},patch=0;
    NativeInference *p=NULL;
    uint8_t *next=NULL;
    // Size and validate the complete chain before allocating. Repeat the
    // same layout calculation to place the filters in that single array.
    for(unsigned pass=0;pass<2;pass++){
        NativeShape shape=info->input;
        InferSource cursor=source;
        for(unsigned i=0;i<count;i++){
            NativeDense d;
            InferWindow g={0};
            const uint8_t *bias=NULL;
            if(cursor.turn&&i&&!(i&63))cursor.turn();
            if(!infer_next(&cursor,&shape,&d,&g,&bias))goto fail;
            unsigned out=infer_bytes(shape),columns=0,stride=0;
            uint64_t bytes=d.weights?infer_layout(&d,g.op,&stride,&columns):0;
            if(!out||(d.weights&&!bytes))goto fail;
            if(!pass){
                if(g.op)head+=sizeof(InferWindow);
                packed+=bytes;
                if(packed>source.limit)return NULL;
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
                l->window=window++;
                g.run=g.op==INFER_CONV?infer_convolve:infer_channels;
                if(!g.left&&!g.top&&d.inputs<=INFER_STEP&&
                   (uint64_t)(shape.width-1)*g.sx+g.kw<=g.width&&
                   (uint64_t)(shape.height-1)*g.sy+g.kh<=g.height){
                    g.whole=1;
                    if(g.op==INFER_AVG_POOL&&g.channels==1){
                        g.run=infer_luma_pool;
                        l->height=INFER_STEP/d.inputs;
                        if(l->height>32)l->height=32;
                        l->blocks=(shape.width-1)/l->height+1;
                        l->tiles=l->blocks*shape.height;
                    }
                }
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
            if(!infer_pack(l,&d,fast,bias,cursor.turn))goto fail;
#ifdef INFER_X64
            if(!g.op)infer_select_rows(l,rows,lanes);
            else if(g.op==INFER_CONV&&g.whole&&g.kw==3&&g.kh==3&&!(g.channels%4)&&
                    g.channels<=32&&!(d.outputs%INFER_COLS)&&l->kernel==infer_avx2){
                l->window->run=infer_conv_quad;
                l->tiles=((shape.width+3)/4)*shape.height*l->blocks;
            }
            else if(g.op==INFER_CONV&&g.whole&&g.channels==1&&g.kw==5&&g.kh==5&&
                    !(g.out_width%4)&&!(d.outputs%INFER_COLS)&&l->kernel==infer_avx2){
                l->window->run=infer_luma_quad;
                l->height=4;l->tiles/=4;
            }
#endif
        }
        if(cursor.left)goto fail;
        if(pass){
            info->output=shape;
            return p;
        }
        if(patch>INFER_STEP)patch=INFER_STEP;
        patch=(patch+63)&~63u;
        head=(head+63)&~63ull;
        uint64_t base=head+lanes*(sizeof(InferLane)+patch)+packed;
        // Bank 1 is idle while the first layer consumes the input. The
        // final output uses the opposite bank to its source. On even chains
        // keep it after the input so a rejected run preserves the last result.
        unsigned out=infer_bytes(shape);
        if(source.buffered){
            if((uint64_t)in+out>source.limit)return NULL;
            unsigned need=in+((count&1)?0:out);
            if(bank[1]<need)bank[1]=need;
            if((count&1)&&bank[0]<out)bank[0]=out;
        }
        uint64_t pages=(base+bank[0]+bank[1]+4095)/4096;
        if(pages>source.limit/4096)return NULL;
        p=native_pages((unsigned)pages);
        if(!p)return NULL;
        next=infer_init(p,(unsigned)head,patch,lanes,workers,count,in,out);
        window=(InferWindow *)(p->layers+count);
        p->scratch[0]=next;
        p->scratch[1]=next+bank[0];
        if(source.buffered)p->out=(count&1)?next:p->scratch[1]+in;
        next=(uint8_t *)p+pages*4096;
    }
fail:
    if(p)native_release(p);
    return NULL;
}
NativeInference *native_infer_prepare(const NativeDense *layers,unsigned count,
                                      unsigned rows,uint64_t workers,int scalar){
    if(!layers||!count)return NULL;
    NativeModelInfo info={.input={1,rows,layers->inputs,layers->input_zero},.layers=count};
    return infer_prepare((InferSource){.dense=layers,.limit=UINT32_MAX},&info,workers,scalar);
}
NativeInference *native_infer_prepare_2d(const NativeLayer *layers,unsigned count,
                                         NativeShape input,NativeShape *output,
                                         uint64_t workers,int scalar){
    if(!layers||!output)return NULL;
    NativeModelInfo info={.input=input,.layers=count};
    NativeInference *p=infer_prepare((InferSource){.image=layers,.limit=UINT32_MAX},&info,workers,scalar);
    if(p)*output=info.output;
    return p;
}

static NativeInference *infer_decode(InferSource source,NativeModelInfo *info,uint64_t workers,int scalar){
    const uint8_t *data=source.data;
    if(!info||!data||source.left<20||source.left>source.limit||
       __builtin_memcmp(data,"NIM1",4)||data[7]>1)return NULL;
    NativeModelInfo model={.input={infer_u32(data+8),infer_u32(data+12),infer_u32(data+16),data[6]},
                           .layers=infer_u16(data+4)};
    source.data+=20;source.left-=20;
    NativeInference *p=infer_prepare(source,&model,workers,scalar);
    if(p&&data[7]){
        if(model.output.channels!=5||model.output.zero!=128)goto invalid;
        for(unsigned i=0;i<p->count;i++){
            const InferWindow *g=p->layers[i].window;
            if(g&&(g->left||g->top))goto invalid;
        }
        p->boxes=1;
    }
    if(p)*info=model;
    return p;
invalid:
    native_release(p);
    return NULL;
}
NativeInference *native_infer_decode(const void *data,size_t bytes,NativeModelInfo *info,
                                     uint64_t workers,int scalar){
    if(bytes>UINT32_MAX)return NULL;
    return infer_decode((InferSource){.data=data,.left=bytes,.limit=UINT32_MAX},info,workers,scalar);
}
