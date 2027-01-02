#pragma once
#ifdef NATIVE_NETWORK_HOST
#include "../../network/frames.h"
enum { VIDEO_PORT=5600 };
static struct {
    FrameRx rx;
    const FrameDecoder *decoder;
    NativeImage layout;
    uint32_t current,replies,errors;
    uint64_t arrival,received,dispatch,decode,decode_sum;
    int decoding;
    uint64_t first,queued,queue_sum;
    unsigned running,busy,submitted,overrun;
} feed;
static void stream_stop(void){
    if(feed.running&&net_host.subscribe)net_host.subscribe(0,0,NULL);
    feed.running=0;
    if(!feed.decoding)infer_pending=NULL;
}
static void stream_release(void){
    if(!feed.rx.data)return;
    stream_stop();
    if(!feed.decoder)native_release(feed.rx.data);
    __builtin_memset(&feed,0,sizeof feed);
}
// NVR1 returns the input sequence and model-coordinate peak, followed by
// clock rate and four intervals. Integers are network order throughout.
static void stream_result(void){
    if(!feed.running||!net_host.reply)return;
    NativeBox b=vision.detected?vision.peak:(NativeBox){0};
    uint32_t words[]={0x4e565231,feed.current,b.x,b.y,b.width,b.height,b.score,
        hz>>32,(uint32_t)hz,feed.decode,vision.mapped-vision.started,
        vision.last-vision.mapped,vision.last-feed.received};
    for(unsigned i=0;i<sizeof words/4;i++)words[i]=__builtin_bswap32(words[i]);
    feed.replies+=net_host.reply(words,sizeof words);
}
static void stream_decoded(void){
    feed.decoding=0;
    const uint8_t *surface=feed.decoder->result();
    feed.decode=ticks()-feed.dispatch;
    if(!surface||frame_start(surface)){
        model_state=INFER_INVALID;feed.errors++;stream_stop();return;
    }
    feed.decode_sum+=feed.decode;
}
static void stream_signal(void){infer_pending=stream_decoded;}
static void stream_dispatch(void){
    feed.dispatch=ticks();
    feed.current=feed.rx.sequence;
    feed.received=feed.arrival;
    if(feed.decoder){
        if(!feed.decoder->submit(feed.rx.data,feed.rx.size,&feed.layout,stream_signal)){
            feed.errors++;return;
        }
        feed.decoding=1;
    }else{
        uint8_t *idle=vision.data;
        vision.data=feed.rx.data;
        feed.rx.data=idle;
        if(frame_start(vision.data)){feed.busy++;return;}
    }
    feed.queue_sum+=feed.dispatch-feed.queued;
    if(!feed.submitted++)feed.first=feed.dispatch;
    model_state=MODEL_RUNNING;
}
// Assemble and scan accepted fragments. Freeze the input from the last
// fragment through dispatch and, for compressed data, the decode fence.
static void stream_packet(const uint8_t *p,unsigned n){
    if(!p){stream_stop();return;}
    if(infer_pending||feed.decoding){feed.overrun++;return;}
    unsigned end=frame_receive(&feed.rx,p,n);
    if(!end)return;
    unsigned len=n-FRAME_HEADER;
    if(feed.rx.remaining+len==feed.rx.size)feed.arrival=ticks();
    if(feed.decoder&&feed.decoder->fragment)feed.decoder->fragment(feed.rx.data,end-len,end);
    if(!feed.rx.remaining){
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
    int compressed=begins(args,"avc ");
    const FrameDecoder *decoder=compressed?decoder_owner:NULL;
    uint8_t *input=decoder?decoder->input():NULL;
    if(compressed&&!input)return "Open an idle hardware decoder first";
    NativeImage layout;
    NativeInference *image=frame_prepare(&args,decoder,&layout);
    uint32_t peer=stream_peer(args);
    if(!image)return "Use model listen avc|rgb|bgr|601|709 width height [crop x y w h] peer-ip";
    unsigned bytes=decoder?decoder->max_bytes:image->input_bytes;
    if(!peer||bytes>FRAME_LIMIT||!net_host.subscribe){
        native_infer_release(image);return "Check source IP, wired lease and 16 MiB limit";
    }
    unsigned pages=(bytes+4095)/4096;
    uint8_t *a=decoder?NULL:native_pages(pages),*b=decoder?input:native_pages(pages);
    if((!decoder&&!a)||!b||!net_host.subscribe(peer,VIDEO_PORT,stream_packet)){
        if(a)native_release(a);
        if(b&&!decoder)native_release(b);
        native_infer_release(image);return "Insufficient memory or UDP port in use";
    }
    frame_close();
    vision.image=image;vision.data=a;vision.repeats=1;
    feed.decoder=decoder;feed.layout=layout;
    feed.rx=(FrameRx){.data=b,.exact=decoder?0:bytes,.capacity=bytes};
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
    ENDL();SAY("Replies ");DEC(feed.replies);SAY(" | decode errors ");DEC(feed.errors);
    SAY(" | decode ticks ");DEC(feed.decode_sum);
}
#else
static void stream_release(void){}
static void stream_result(void){}
#endif
