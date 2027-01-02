#pragma once
// Foreground owns the session. Both stages reuse the loaded model's input
// bank. The frame remains owned until both callbacks have retired.
static struct {
    NativeInference *image;
    uint8_t *data;
    uint64_t started,mapped,elapsed,conversion,last;
    NativeBox peak;
    unsigned repeats,completed;
    int detected;
} vision;

static void stream_release(void);
static void frame_close(void){
    stream_release();
    if(vision.image)native_infer_release(vision.image);
    if(vision.data)native_release(vision.data);
    __builtin_memset(&vision,0,sizeof vision);
}
static void stream_result(void);
static int frame_start(const uint8_t *source);
static void frame_done(void *ctx,int status){
    (void)ctx;
    if(!status){
        vision.detected=!native_infer_peak(model_plan,&model_info,model_plan->out,
                                           model_plan->output_bytes,&vision.peak);
        vision.conversion+=vision.mapped-vision.started;
        uint64_t now=ticks();
        vision.elapsed+=now-vision.started;
        vision.last=now;
        stream_result();
        if(++vision.completed<vision.repeats){
            status=frame_start(vision.data);
            if(!status)return;
        }
    }
    model_state=status;
}
static void frame_mapped(void *ctx,int status){
    (void)ctx;
    vision.mapped=ticks();
    NativeInference *p=model_plan;
    if(!status)status=native_infer_submit(p,p->scratch[1],p->input_bytes,p->out,p->output_bytes,
                                        frame_done,NULL);
    if(status)model_state=status;
}
static int frame_start(const uint8_t *source){
    NativeInference *p=vision.image;
    vision.started=ticks();
    return native_infer_submit(p,source,p->input_bytes,model_plan->scratch[1],
                               p->output_bytes,frame_mapped,NULL);
}
static int frame_number(const char **args){
    const char *s=*args;
    unsigned n=0;
    while(*s>='0'&&*s<='9'){
        n=n*10+*s++-'0';
        if(n>65535)return 0;
    }
    if(s==*args||*s!=' ')return 0;
    *args=s+1;
    return n;
}
static NativeInference *frame_prepare(const char **args,const FrameDecoder *decoder,NativeImage *layout){
    const char *s=*args;
    unsigned mode=begins(s,"rgb ")?INFER_RGB:begins(s,"bgr ")?INFER_BGR:
                  begins(s,"601 ")?INFER_NV12_601:begins(s,"709 ")?INFER_NV12_709:0;
    if(!mode&&!decoder)return NULL;
    s+=4;
    unsigned w=frame_number(&s),h=frame_number(&s);
    if(!w||!h)return NULL;
    NativeImage f={.width=w,.height=h,.crop_width=w,.crop_height=h,.format=mode,
                   .gain_q8=256,.pitch=w*3};
    if(begins(s,"crop ")){
        s+=5;
        f.x=frame_number(&s);f.y=frame_number(&s);
        f.crop_width=frame_number(&s);f.crop_height=frame_number(&s);
    }
    if(mode>=INFER_NV12_601){f.pitch=w;f.uv_offset=w*h;f.uv_pitch=(w+1)&~1u;}
    if(decoder&&!decoder->describe(&f))return NULL;
    NativeShape shape=model_info.input;
    shape.zero=0;
    uint64_t mask=0;
    for(unsigned i=0;i<model_plan->workers;i++)mask|=1ull<<model_plan->lane[i].worker;
    *args=s;
    if(layout)*layout=f;
    return native_image_prepare(f,shape,mask,0);
}
static const char *frame_file(const char *args,int remote_io){
    NativeInference *p=frame_prepare(&args,NULL,NULL);
    if(!p)return "Use model frame rgb|bgr|601|709 width height [crop x y w h] /path";
    uint8_t *data=NULL;
    if(p->input_bytes>(32u<<20)||ws_read_blob(remote_io,args,&data,p->input_bytes)!=p->input_bytes){
        native_infer_release(p);
        if(data)native_release(data);
        return "Expected an exact-size frame up to 32 MiB";
    }
    frame_close();
    vision.image=p;vision.data=data;vision.repeats=1;
    if(frame_start(vision.data)){frame_close();return "Frame workers busy";}
    model_state=MODEL_RUNNING;
    return NULL;
}
static void frame_report(Report *r){
    if(!vision.completed||model_state==MODEL_RUNNING)return;
    ENDL();
    if(vision.detected){
        NativeBox b=vision.peak;
        SAY("Peak ");DEC(b.score);SAY(" at ");DEC(b.x);SAY(",");DEC(b.y);
        SAY(" size ");DEC(b.width);SAY("x");DEC(b.height);ENDL();
    }
    SAY("Frames ");DEC(vision.completed);SAY(" | mapping ticks ");DEC(vision.conversion);
    SAY(" | total ticks ");DEC(vision.elapsed);SAY(" | Hz ");DEC(hz);
}
