#include "../../xhci/iso.h"
typedef struct {
    IsoPipe pipe;
    AudioFormat fmt;
    unsigned frames,packets,samples,xruns;
    uint8_t active,finished,error,peak;
} UsbPcm;
static EngineChannel *ua_channel(UsbPcm *a){return iso_channel(&a->pipe);}
struct UsbAudio {
    UsbPcm stream[2];
    char label[32];
};
_Static_assert(sizeof(struct UsbAudio)<=3072,"USB audio state exceeds control page");
// EP0 accesses only the three-byte sampling control after configuration.
static int ua_bind(XSlot *s,const AudioFormat *fmt){
    if(s->cls==USB_STORAGE||s->protocol){
        s->audio=xpage(NULL,1);
        if(!s->audio)return 0;
    }else{
        s->audio=(void *)(s->data+1024);
        zero((UINT8*)s->audio,sizeof(*s->audio));
    }
    UsbHostPath path=usb_host_path(s);
    char *p=number(append_text(s->audio->label,"USB "),usb_host_number(s));
    p=number(append_text(p,"."),path.root);
    for(unsigned route=path.route;route;route>>=4)p=number(append_text(p,"."),route&15);
    unsigned added=0;
    for(unsigned in=0;in<2;in++)if(fmt[in].alt){
        s->audio->stream[in].fmt=fmt[in];
        added+=sound_add(in,s->audio->label,s,0);
    }
    if(!added)return 0;
    sound.status="USB audio available   /   48 kHz PCM";
    if(!audio_busy())sound_restore();
    return 1;
}
static void ua_disconnect(XSlot *s){
    for(unsigned in=0;in<2;in++){
        s->audio->stream[in].active=0;
        sound_remove(in,s);
    }
}
static int ua_stop_locked(XSlot *s,unsigned in){
    UsbPcm *a=s->audio->stream+in;
    a->active=0;
    if(in){sound.listening=0;sound.peak=0;}else sound.playing=0;
    int ok=iso_close(s,&a->pipe);
    if(s->retiring||!usb_host_setup(s,(UsbSetup){1,11,0,a->fmt.iface,0}))ok=0;
    if(!ok)a->pipe.fault=1;
    return ok;
}
// Generate output directly into returned DMA slices. Meter completed IN
// slices in place. No intermediate PCM queue or saved microphone data.
static int ua_fill(UsbPcm *a,unsigned i){
    AudioFormat *f=&a->fmt;
    if(f->ep&1)iso_post(&a->pipe,i,f->packet);
    else if(a->frames<PCM_FRAMES){
        int16_t *p=(void *)(iso_buffer(&a->pipe,i));
        pcm_ping(p,a->frames,48,f->channels,sound.channels[0].level);
        a->frames+=48;
        iso_post(&a->pipe,i,96*f->channels);
    }else return 0;
    return 1;
}
static void ua_event(XSlot *s,UINT64 ptr,unsigned ep,unsigned result,unsigned left){
    unsigned in=ep&1;
    UsbPcm *a=s->audio->stream+in;
    if(!a->active||a->finished||ep!=a->pipe.ep)return;
    unsigned bytes=0;
    int i=iso_complete(s,&a->pipe,ptr,result,left,&bytes);
    if(i==ISO_XRUN){a->xruns++;return;}
    if(i==-1)return;
    // Mono and stereo PCM16 frames have power-of-two sizes.
    if(i<0||(bytes&(2*a->fmt.channels-1))){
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
    // The queued playback tail already has a watchdog. Only ring the
    // doorbell for fresh work and finish on the last hardware completion.
    if(!ua_fill(a,i))a->finished=!channel_live(ua_channel(a));
    else if(!iso_arm(s,&a->pipe))a->finished=1;
}
static int ua_start_locked(XSlot *s,unsigned in){
    UsbPcm *a=s->audio->stream+in;
    AudioFormat f=a->fmt;
    if(!iso_open(s,&a->pipe,f.ep,f.packet,3))return 0;
    if(!usb_host_setup(s,(UsbSetup){1,11,f.alt,f.iface,0})||s->retiring)goto failed;
    if(f.set_rate){
        UINT8 *rate=usb_host_status(s);
        rate[0]=0x80;rate[1]=0xbb;rate[2]=0;
        if(!xcontrol(s,0x122,0x100,f.address,rate,3,NULL)||s->retiring)goto failed;
    }
    a->frames=a->packets=a->finished=a->error=a->peak=a->samples=0;
    a->active=1;
    for(unsigned i=0;i<a->pipe.depth;i++)ua_fill(a,i);
    if(!iso_arm(s,&a->pipe))goto failed;
    if(in)sound.listening=1;else sound.playing=1;
    sound.status="USB audio   /   48 kHz   /   isochronous DMA";
    return 1;
failed:
    if(!s->retiring)ua_stop_locked(s,in);
    return 0;
}
static int ua_stream(XSlot *s,unsigned in,int start){
    if(!xlock(s))return 0;
    int ok=!s->storage_probe&&s==sound_usb(in)&&(start?ua_start_locked(s,in):ua_stop_locked(s,in));
    xunlock(s);
    return ok;
}
