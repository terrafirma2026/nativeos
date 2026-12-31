#include "iso.h"
typedef struct {
    IsoPipe pipe;
    AudioFormat fmt;
    unsigned active,frames,packets,finished,error,peak,samples,xruns;
} UsbPcm;
static EngineChannel *ua_channel(UsbPcm *a){return &a->pipe.ring->channel;}
struct UsbAudio {
    UsbPcm stream[2];
    char label[32];
};
_Static_assert(sizeof(struct UsbAudio)<=3072,"USB audio state exceeds control page");
// EP0 accesses only the three-byte sampling control after configuration.
static int ua_bind(XSlot *s,const AudioFormat *fmt,unsigned cfg){
    if(!xctrl(s,0x900,cfg,0,0)||s->retiring)return 0;
    s->audio=(void *)(s->data+1024);
    zero((UINT8*)s->audio,sizeof(*s->audio));
    UsbHostPath path=usb_host_path(s);
    char *p=number(append_text(s->audio->label,"USB "),s->host-xhosts+1);
    p=number(append_text(p,"."),path.root);
    for(unsigned route=path.route;route;route>>=4)p=number(append_text(p,"."),route&15);
    unsigned added=0;
    for(unsigned in=0;in<2;in++)if(fmt[in].alt){
        s->audio->stream[in].fmt=fmt[in];
        added+=sound_add(in,s->audio->label,s,0);
    }
    if(added){
        sound.status="USB audio available   /   48 kHz PCM";
        if(!audio_busy())sound_restore();
    }
    return added!=0;
}
static void ua_disconnect(XSlot *s){
    for(unsigned in=0;in<2;in++){
        s->audio->stream[in].active=0;
        sound_remove(in,s);
    }
}
static unsigned ua_other(XSlot *s,unsigned in){
    IsoPipe *p=&s->audio->stream[!in].pipe;
    return p->configured?p->ep:0;
}
static int ua_stop_locked(XSlot *s,unsigned in){
    UsbPcm *a=s->audio->stream+in;
    a->active=0;
    if(in){sound.listening=0;sound.peak=0;}else sound.playing=0;
    int ok=iso_close(s,&a->pipe,ua_other(s,in));
    if(s->retiring||!xctrl(s,0x0b01,0,a->fmt.iface,0))ok=0;
    if(!ok)a->pipe.fault=1;
    return ok;
}
// Generate output directly into returned DMA slices. Meter completed IN
// slices in place. No intermediate PCM queue or saved microphone data.
static void ua_fill(UsbPcm *a,unsigned i){
    AudioFormat *f=&a->fmt;
    if(f->ep&1)iso_post(&a->pipe,i,f->packet);
    else if(a->frames<PCM_FRAMES){
        int16_t *p=(void *)(iso_buffer(&a->pipe,i));
        pcm_ping(p,a->frames,48,f->channels,sound.channels[0].level);
        a->frames+=48;
        iso_post(&a->pipe,i,96*f->channels);
    }
}
static void ua_event(XSlot *s,UINT64 ptr,unsigned ep,unsigned result,unsigned left){
    unsigned in=ep&1;
    UsbPcm *a=s->audio->stream+in;
    if(!a->active||a->finished||ep!=a->pipe.ep)return;
    // An empty isochronous ring has no completed TD. By the time its
    // event is drained the pointer can already refer to a refilled slice.
    if(result==14||result==15){
        if(result==14+in){
            a->xruns++;
            if(channel_live(ua_channel(a)))xkick(s,ep);
        }
        return;
    }
    unsigned bytes=0;
    int i=iso_complete(&a->pipe,ptr,result,left,&bytes);
    if(i==-1)return;
    if(i<0||bytes%(2*a->fmt.channels)){
        a->error=result?result:1;a->finished=1;return;
    }
    a->packets++;
    if(in){
        unsigned peak=pcm_peak((void *)(iso_buffer(&a->pipe,i)),bytes/2);
        if(peak>a->peak)a->peak=peak;
        a->samples+=bytes/2;
        if(!(a->packets%32)){
            sound.peak=a->peak*sound.channels[1].level/100;a->peak=0;
        }
    }
    ua_fill(a,(unsigned)i);
    if(!channel_live(ua_channel(a)))a->finished=1;
    else if(channel_arm(ua_channel(a),channel_deadline(ticks(),ticks_ms(250))))xkick(s,ep);
}
static int ua_start_locked(XSlot *s,unsigned in){
    UsbPcm *a=s->audio->stream+in;
    AudioFormat f=a->fmt;
    if(!iso_open(s,&a->pipe,f.ep,f.packet,3,ua_other(s,in)))return 0;
    if(!xctrl(s,0x0b01,f.alt,f.iface,0)||s->retiring)goto failed;
    if(f.set_rate){
        s->data[0]=0x80;s->data[1]=0xbb;s->data[2]=0;
        if(!xctrl(s,0x0122,0x100,f.address,3)||s->retiring)goto failed;
    }
    a->frames=a->packets=a->finished=a->error=a->peak=a->samples=0;
    a->active=1;
    for(unsigned i=0;i<a->pipe.depth;i++)ua_fill(a,i);
    if(!channel_arm(ua_channel(a),channel_deadline(ticks(),ticks_ms(250))))goto failed;
    xkick(s,f.ep);
    if(in)sound.listening=1;else sound.playing=1;
    sound.status="USB audio   /   48 kHz   /   isochronous DMA";
    return 1;
failed:
    if(!s->retiring)ua_stop_locked(s,in);
    return 0;
}
static int ua_stream(XSlot *s,unsigned in,int start){
    if(!xlock(s))return 0;
    int ok=s->ready&&s==sound_usb(in)&&(start?ua_start_locked(s,in):ua_stop_locked(s,in));
    xunlock(s);
    return ok;
}
