#pragma once
#include "format.h"
#include "../../inference/files.h"
// The local and operator consoles share a single prepared session. A parked
// filesystem call owns it until return. Only the completion publishes results.
enum { MODEL_READY=-1, MODEL_RUNNING=-2 };
static NativeInference *model_plan;
static NativeModelInfo model_info;
static int model_state;
#include "../../drivers/video/decoder.h"
#include "frame.h"
#include "stream.h"
#ifdef INFER_X64
#include "media.h"
// Power requests suspend ordinary foreground dispatch. Drain one completion
// per turn and retain the surface until the last reader has returned.
static int model_idle(void){
#ifdef NATIVE_NETWORK_HOST
    if(feed.running)stream_stop();
#endif
    if(infer_ready())infer_turn();
    return !infer_active&&!infer_pending&&(vcs.state==VCS_IDLE||vcs_close());
}
#endif
static void model_done(void *ctx,int status){
    (void)ctx;
    model_state=status;
}
static const char *model_load(const char *path,int remote_io){
    uint64_t mask=0;
    if(*path>='0'&&*path<='9'){
        do{
            unsigned digit=*path++-'0';
            if(mask>UINT64_MAX/10||(mask==UINT64_MAX/10&&digit>5))return "Invalid worker mask";
            mask=mask*10+digit;
        }while(*path>='0'&&*path<='9');
        if(*path++!=' ')return "Use model load [mask] /path";
    }
    enum { LIMIT=64u<<20 };
    NativeInference *p=infer_load(path,(InferSource){.limit=LIMIT,.buffered=1},&model_info,mask,0,remote_io);
    if(!p)return "Cannot load model. Check NIM1 data, file, memory and workers.";
    frame_close();
    if(model_plan)native_infer_release(model_plan);
    model_plan=p;model_state=MODEL_READY;
    return NULL;
}
static void model_shape(Report *r,NativeShape s){
    DEC(s.width);SAY("x");DEC(s.height);SAY("x");DEC(s.channels);
    SAY(" zero ");DEC(s.zero);
}
static const char *model_action(const char *args,Report *r,int remote_io){
    NativeInference *p=model_plan;
#ifdef INFER_X64
    if(begins(args,"media ")&&(feed.running||model_state==MODEL_RUNNING))
        return "Stop the active job first";
    if(begins(args,"media decode "))return media_decode_file(args+13,r,remote_io);
    if(begins(args,"media save "))return media_save_file(args+11,r,remote_io);
    if(same_text(args,"media close")){
        if(!vcs_close())return "Video still active";
        SAY("Video engine closed");return NULL;
    }
    if(same_text(args,"media open")){
        if(!vcs_open())return "Media unavailable";
        SAY("Media wake requested");return NULL;
    }
    if(same_text(args,"media")){skl_media_info(r);return NULL;}
#endif
    if(!*args||same_text(args,"result")){
        if(!p)return "No model loaded. Use model load [mask] /path";
        SAY("Layers ");DEC(model_info.layers);SAY(" | workers ");DEC(p->workers);ENDL();
        SAY("Input ");model_shape(r,model_info.input);
        SAY(" | output ");model_shape(r,model_info.output);ENDL();
#ifdef NATIVE_NETWORK_HOST
        stream_report(r);
        if(feed.rx.data)ENDL();
#endif
        if(model_state==MODEL_RUNNING)SAY("Running");
        else if(model_state==INFER_OK){
            SAY("Output bytes ");DEC(p->output_bytes);SAY(" |");
            for(unsigned i=0;i<p->output_bytes&&i<16;i++){SAY(" ");DEC(p->out[i]);}
            if(p->output_bytes>16)SAY(" ...");
            frame_report(r);
        }else if(model_state==INFER_CANCELLED)SAY("Cancelled");
        else if(model_state!=MODEL_READY)return "Inference failed";
        else SAY("Ready");
        return NULL;
    }
#ifdef NATIVE_NETWORK_HOST
    if(same_text(args,"stop")){
        stream_stop();SAY("Stopped accepting frames");return NULL;
    }
    if(feed.running)return "Use model stop before changing the session";
#endif
    if(same_text(args,"cancel")&&model_state==MODEL_RUNNING){
        native_infer_cancel(vision.image);
        native_infer_cancel(p);SAY("Cancellation requested");return NULL;
    }
    if(model_state==MODEL_RUNNING)return "Model running";
    if(begins(args,"load ")){
        const char *error=model_load(args+5,remote_io);
        if(!error)SAY("Model loaded");
        return error;
    }
    if(same_text(args,"close")){
        frame_close();
        if(p)native_infer_release(p);
        model_plan=NULL;SAY("Model closed");return NULL;
    }
    if(!p)return "Load a model first";
#ifdef NATIVE_NETWORK_HOST
    if(begins(args,"listen ")){
        const char *error=stream_open(args+7);
        if(!error)SAY("Receiving UDP 5600");
        return error;
    }
#endif
    if(begins(args,"frame ")){
        const char *error=frame_file(args+6,remote_io);
        if(!error)SAY("Started. Use model result");
        return error;
    }
    if(same_text(args,"bench")){
        if(!vision.data||!vision.completed)return "Load a frame first";
        stream_release();
        if(frame_start(vision.data))return "Frame workers busy";
        vision.elapsed=vision.conversion=vision.completed=0;
        vision.repeats=101;model_state=MODEL_RUNNING;
        SAY("Started. Use model result");return NULL;
    }
    if(begins(args,"run ")){
        int rc=infer_run_file(p,args+4,remote_io,model_done);
        if(rc==INFER_INVALID)return "Expected an exact-size input file";
        if(rc)return "Cannot submit. Check worker availability.";
        frame_close();
        model_state=MODEL_RUNNING;
        SAY("Started. Use model result");return NULL;
    }
    if(begins(args,"save ")){
        if(model_state!=INFER_OK)return "No completed output";
        int rc=ws_create_blob(remote_io,args+5,p->out,p->output_bytes);
        if(rc==1)return "Choose a new writable file";
        if(rc)return "Write failed. File may be incomplete.";
        SAY("Output saved");return NULL;
    }
    return MODEL_USAGE;
}
int lab_model(const char *args,uint8_t *out,unsigned cap,int remote_io){
    static int busy;
    Report text={out,0,cap},*r=&text;
    const char *error="Model busy";
    if(!busy){
        busy=1;
        error=model_action(args,r,remote_io);
        busy=0;
    }
    if(error)SAY(error);
    ENDL();
    return error?-(int)r->n:(int)r->n;
}
