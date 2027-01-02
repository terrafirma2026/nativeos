#pragma once
#ifdef NATIVE_NETWORK_HOST
#include "../../network/frames.h"
enum { VIDEO_PORT=5600 };
static struct {
    FrameRx rx;
    uint64_t first,queued,queue_sum;
    unsigned running,busy,submitted,overrun;
} feed;
static void stream_stop(void){
    if(feed.running&&net_host.subscribe)net_host.subscribe(0,0,NULL);
    feed.running=0;
    infer_pending=NULL;
}
static void stream_release(void){
    if(!feed.rx.data)return;
    stream_stop();
    native_release(feed.rx.data);
    __builtin_memset(&feed,0,sizeof feed);
}
static void stream_dispatch(void){
    uint8_t *idle=vision.data;
    vision.data=feed.rx.data;
    feed.rx.data=idle;
    if(frame_start()){feed.busy++;return;}
    feed.queue_sum+=vision.started-feed.queued;
    if(!feed.submitted++)feed.first=vision.started;
    model_state=MODEL_RUNNING;
}
// Only assemble and signal here. A completed frame waiting for dispatch
// is immutable. The other slot belongs to the image workers.
static void stream_packet(const uint8_t *p,unsigned n){
    if(!p){stream_stop();return;}
    if(infer_pending){feed.overrun++;return;}
    if(frame_receive(&feed.rx,p,n)){
        feed.queued=ticks();
        infer_pending=stream_dispatch;
    }
}
static uint32_t stream_peer(const char *s){
    uint32_t ip=0;
    for(unsigned i=0;i<4;i++){
        unsigned v=0;
        if(*s<'0'||*s>'9')return 0;
        while(*s>='0'&&*s<='9'){
            v=v*10+*s++-'0';
            if(v>255)return 0;
        }
        if(*s++!=(i==3?0:'.'))return 0;
        ip=(ip<<8)|v;
    }
    return ip>>24&&ip>>24<224?ip:0;
}
static const char *stream_open(const char *args){
    NativeInference *image=frame_prepare(&args);
    uint32_t peer=stream_peer(args);
    if(!image)return "Use model listen rgb|bgr|601|709 width height peer-ip";
    unsigned bytes=image->input_bytes;
    if(!peer||bytes>FRAME_LIMIT||!net_host.subscribe){
        native_infer_release(image);return "Check source IP, wired lease and 16 MiB limit";
    }
    unsigned pages=(bytes+4095)/4096;
    uint8_t *a=native_pages(pages),*b=native_pages(pages);
    if(!a||!b||!net_host.subscribe(peer,VIDEO_PORT,stream_packet)){
        if(a)native_release(a);
        if(b)native_release(b);
        native_infer_release(image);return "Insufficient memory or UDP port in use";
    }
    frame_close();
    vision.image=image;vision.data=a;vision.repeats=1;
    feed.rx=(FrameRx){.data=b,.exact=bytes,.capacity=bytes};
    feed.running=1;model_state=MODEL_READY;
    return NULL;
}
static void stream_report(Report *r){
    if(!feed.rx.data)return;
    SAY(feed.running?"UDP 5600":"Stopped");
    SAY(" | complete ");DEC(feed.rx.complete);SAY(" | partial ");DEC(feed.rx.lost);
    SAY(" | gaps ");DEC(feed.rx.gaps);SAY(" | duplicate ");DEC(feed.rx.duplicate);
    SAY(" | stale ");DEC(feed.rx.stale);SAY(" | invalid ");DEC(feed.rx.bad);
    SAY(" | busy ");DEC(feed.busy);SAY(" | queue drops ");DEC(feed.overrun);ENDL();
    SAY("Dispatched ");DEC(feed.submitted);SAY(" | queue ticks ");DEC(feed.queue_sum);
    if(vision.completed){SAY(" | span ticks ");DEC(vision.last-feed.first);}
}
#else
static void stream_release(void){}
#endif
