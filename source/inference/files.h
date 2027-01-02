#pragma once
#include "../filesystem/blob.h"

static NativeInference *infer_load(const char *path,InferSource src,NativeModelInfo *info,
                                  uint64_t workers,int scalar,int remote_io){
    if(!info)return NULL;
    uint8_t *data=NULL;
    src.left=ws_read_blob(remote_io,path,&data,src.limit);
    if(!src.left)return NULL;
    src.data=data;src.turn=device_turn;
    NativeInference *p=infer_decode(src,info,workers,scalar);
    native_release(data);
    return p;
}
NativeInference *native_infer_load(const char *path,unsigned limit,NativeModelInfo *info,
                                   uint64_t workers,int scalar){
    return infer_load(path,(InferSource){.limit=limit},info,workers,scalar,0);
}
static int infer_run_file(NativeInference *p,const char *path,int remote_io,NativeInferred done){
    uint8_t *input=p->scratch[1];
    if(!ws_read_blob(remote_io,path,&input,p->input_bytes))return INFER_INVALID;
    return native_infer_submit(p,input,p->input_bytes,p->out,p->output_bytes,done,NULL);
}
