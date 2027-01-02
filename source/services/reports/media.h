#pragma once
static const char *media_info(Report *r){
    const FrameDecoder *d=decoder_driver;
    if(!d){SAY("No hardware AVC decoder");return NULL;}
    SAY(d->name);SAY(" | AVC | max bytes ");DEC(d->max_bytes);
    if(d->report){ENDL();d->report(r);}
    return NULL;
}
static const char *media_action(const char *args,Report *r,int remote_io){
    if(model_state==MODEL_RUNNING)return "Stop the active job first";
#ifdef NATIVE_NETWORK_HOST
    if(feed.running)return "Stop the active job first";
#endif
    if(same_text(args,"close")){
        if(!decoder_close())return "Video still active";
        SAY("Video engine closed");return NULL;
    }
    if(!decoder_driver)return "No hardware AVC decoder";
    if(same_text(args,"open")){
        if(!decoder_open())return "Media unavailable";
        SAY("Media wake requested");return NULL;
    }
    const FrameDecoder *d=decoder_owner;
    if(!d||!d->input())return "Open an idle hardware decoder first";
    if(begins(args,"decode ")){
        uint8_t *input=NULL;
        unsigned bytes=ws_read_blob(remote_io,args+7,&input,d->max_bytes);
        if(!bytes)return "Cannot read H.264 access unit";
        int ok=d->submit(input,bytes,NULL,NULL);
        native_release(input);
        if(!ok)return "Need idle decoder and baseline IDR";
        SAY("Decode submitted");return NULL;
    }
    if(begins(args,"save ")){
        if(!d->readback)return "NV12 readback unavailable";
        unsigned bytes=d->readback(NULL);
        if(!bytes)return "No decoded frame";
        uint8_t *dst=native_pages((bytes+4095)/4096);
        if(!dst)return "Memory unavailable";
        int rc=d->readback(dst)!=bytes||ws_create_blob(remote_io,args+5,dst,bytes);
        native_release(dst);
        if(rc)return "Cannot save NV12";
        SAY("NV12 bytes ");DEC(bytes);return NULL;
    }
    return "Use model media [open|close|decode PATH|save PATH]";
}
