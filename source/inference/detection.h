#pragma once
// Apply a signed quarter-pixel centre correction to a receptive field.
// Round the origin once, then clip both ends to the visible input.
static uint32_t infer_extent(uint64_t *origin,uint64_t span,unsigned offset,
                             unsigned size,unsigned limit){
    if(!size)size=1;
    int64_t start=((int64_t)(4*(*origin)+2*span)+offset-128-2*(int)size+2)>>2;
    int64_t end=start+size;
    if(start>=limit)start=limit-1;
    if(start<0)start=0;
    *origin=start;
    if(end<=start)return 1;
    return (end>limit?limit:end)-start;
}
// Derive the receptive field of a valid spatial model.
// Work backwards from a single output cell. A stride on a singleton axis
// cannot affect its origin. Reject offset or clipped boxes instead of guessing their layout.
int native_infer_peak(const NativeInference *p,const NativeModelInfo *info,
                      const uint8_t *scores,size_t bytes,NativeBox *box){
    if(!p||!info||!scores||!box||p->count!=info->layers||
       info->output.channels!=(p->boxes?5u:1u)||infer_bytes(info->output)!=p->output_bytes||
       bytes<p->output_bytes||infer_bytes(info->input)!=p->input_bytes)return INFER_INVALID;
    unsigned best=0;
    if(p->boxes){
        for(unsigned i=5;i<p->output_bytes;i+=5)if(scores[i]>scores[best])best=i;
        scores+=best;
        best/=5;
    }else{
        uint8_t peak=0;
        for(unsigned i=0;i<p->output_bytes;i++)if(scores[i]>peak)peak=scores[i];
        while(best<p->output_bytes&&scores[best]!=peak)best++;
        if(best==p->output_bytes)return INFER_INVALID;
        scores+=best;
    }
    uint64_t x=best%info->output.width,y=best/info->output.width,w=1,h=1;
    for(unsigned i=p->count;i;i--){
        const InferWindow *g=p->layers[i-1].window;
        if(!g)continue;
        if(!g->op||g->left||g->top)return INFER_INVALID;
        x*=g->sx;y*=g->sy;
        w=(w-1)*g->sx+g->kw;h=(h-1)*g->sy+g->kh;
        if(x+w>g->width||y+h>g->height)return INFER_INVALID;
    }
    if(p->boxes){
        w=infer_extent(&x,w,scores[1],scores[3],info->input.width);
        h=infer_extent(&y,h,scores[2],scores[4],info->input.height);
    }
    *box=(NativeBox){x,y,w,h,scores[0]};
    return INFER_OK;
}
