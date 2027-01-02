#pragma once
// Derive the receptive field of a valid, single-score spatial model.
// Work backwards from a single output cell. A stride on a singleton axis
// cannot affect its origin. Reject offset or clipped boxes instead of guessing their layout.
int native_infer_peak(const NativeInference *p,const NativeModelInfo *info,
                      const uint8_t *scores,size_t bytes,NativeBox *box){
    if(!p||!info||!scores||!box||p->count!=info->layers||
       info->output.channels!=1||infer_bytes(info->output)!=p->output_bytes||
       bytes<p->output_bytes||infer_bytes(info->input)!=p->input_bytes)return INFER_INVALID;
    uint8_t peak=0;
    for(unsigned i=0;i<p->output_bytes;i++)if(scores[i]>peak)peak=scores[i];
    unsigned best=0;
    while(best<p->output_bytes&&scores[best]!=peak)best++;
    if(best==p->output_bytes)return INFER_INVALID;
    uint64_t x=best%info->output.width,y=best/info->output.width,w=1,h=1;
    for(unsigned i=p->count;i;i--){
        const InferWindow *g=p->layers[i-1].window;
        if(!g)continue;
        if(!g->op||g->left||g->top)return INFER_INVALID;
        x*=g->sx;y*=g->sy;
        w=(w-1)*g->sx+g->kw;h=(h-1)*g->sy+g->kh;
        if(x+w>g->width||y+h>g->height)return INFER_INVALID;
    }
    *box=(NativeBox){x,y,w,h,scores[best]};
    return INFER_OK;
}
