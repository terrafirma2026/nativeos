// No device I/O. Exercise the same config walker, DMA producer and event
// consumer as hardware with an in-memory xHCI ring and doorbell.
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include "native.c"
static int audio_config(UsbConfig *cfg,const uint8_t *p,unsigned n,unsigned speed,unsigned route){
    return usb_parse_config(cfg,p,n,speed,route)&&cfg->function.cls==USB_AUDIO;
}
static void formats(void){
    uint8_t p[]={
        9,2,0,0,2,1,0,128,50,
        9,4,0,0,0,1,1,0,0,
        9,4,5,0,0,1,2,0,0,
        9,4,5,3,1,1,2,0,0,
        7,36,1,2,0,1,0,
        14,36,2,1,2,2,16,2,0x44,0xac,0,0x80,0xbb,0,
        9,5,3,9,192,0,1,0,0,
        7,37,1,1,0,0,0
    };
    UsbConfig c;
    p[2]=sizeof p;
    for(unsigned n=0;n<sizeof p;n++){
        p[2]=n;assert(!audio_config(&c,p,n,1,0));
    }
    p[2]=sizeof p;
    assert(audio_config(&c,p,sizeof p,1,0)&&c.function.cls==1);
    AudioFormat f=c.audio[0];
    assert(f.iface==5&&f.alt==3&&f.ep==6&&f.channels==2&&f.set_rate);
    assert(!audio_config(&c,p,sizeof p,2,0));
    p[61]=0;p[62]=1;
    assert(audio_config(&c,p,sizeof p,1,0)&&c.audio[0].packet==256);
    p[61]=1;assert(!audio_config(&c,p,sizeof p,1,0));
    p[61]=0;p[69]=129;assert(!audio_config(&c,p,sizeof p,1,0)); // MaxPacketsOnly
    p[61]=192;p[62]=0;p[69]=1;
    uint8_t duplex[sizeof p+sizeof p-18];
    memcpy(duplex,p,sizeof p);memcpy(duplex+sizeof p,p+18,sizeof p-18);
    uint8_t *mic=duplex+sizeof p;
    duplex[2]=sizeof duplex;duplex[4]=3;
    mic[2]=mic[11]=7;mic[59-18]=0x83;mic[60-18]=5;
    assert(audio_config(&c,duplex,sizeof duplex,1,0));
    assert(c.audio[0].iface==5&&c.audio[1].iface==7);
    mic[2]=mic[11]=5;
    assert(!audio_config(&c,duplex,sizeof duplex,1,0));
    p[60]=5;assert(!audio_config(&c,p,sizeof p,1,0)); // Async OUT needs feedback.
    p[59]=0x83;p[61]=100;p[47]=1;
    assert(audio_config(&c,p,sizeof p,1,0)&&c.audio[1].ep==7&&c.audio[1].channels==1);
    p[63]=4;assert(audio_config(&c,p,sizeof p,3,0));
    p[69]=0;assert(!audio_config(&c,p,sizeof p,3,0)); // Multiple rates, no SET_CUR.
    p[69]=1;p[50]=254;assert(!audio_config(&c,p,sizeof p,3,0));
    p[50]=0;assert(audio_config(&c,p,sizeof p,3,0)); // Continuous range.
    p[56]=0;p[55]=0;assert(!audio_config(&c,p,sizeof p,3,0));
}
static XTrb iso_ring[256];
static UINT32 db[2];
static UINT8 dma[4096] __attribute__((aligned(4096)));
static UINT64 posted_trb(IsoPipe *p,unsigned i){
    assert(p->stream.posted[i]);
    return (UINTN)p->ring->p[p->stream.posted[i]-1];
}
static void capture(void){
    struct UsbAudio state={0};
    XHost host={.db=(UINT8*)db};
    XSlot s={.host=&host,.slot=1,.audio=&state,.ready=1,.rx={.p=iso_ring,.cycle=1,.ep=7,.kind=USB_PIPE_ISO}};
    UsbPcm *a=state.stream+1;
    a->fmt=(AudioFormat){.alt=1,.channels=1,.packet=100,.ep=7};
    a->pipe=(IsoPipe){.dma=dma,.ring=&s.rx,.configured=1,.ep=7};
    iso_layout(&a->pipe,a->fmt.packet);
    a->active=1;
    hz=3000000000ULL;
    assert(sound_add(1,"USB test",&s,0));
    sound.listening=1;sound.channels[1].muted=0;
    for(unsigned i=0;i<a->pipe.depth;i++)ua_fill(a,i);
    UINT64 next=posted_trb(&a->pipe,0);
    EngineChannel *c=ua_channel(a);
    ua_event(&s,next,5,13,0);
    assert(!a->packets&&posted_trb(&a->pipe,0)==next);
    ua_event(&s,next,7,15,0);
    assert(a->xruns==1&&!a->finished&&!a->error&&!a->packets&&channel_pending(c)==a->pipe.depth);
    assert(posted_trb(&a->pipe,0)==next&&db[1]==7);
    ua_event(&s,next,7,14,0);
    assert(a->xruns==1&&posted_trb(&a->pipe,0)==next);
    for(unsigned i=0;i<1024;i++){
        unsigned k=i%a->pipe.depth;
        ((int16_t*)(dma+k*a->pipe.stride))[1]=-32768;
        UINT64 ptr=posted_trb(&a->pipe,k);
        assert(ptr==(UINTN)iso_ring[i%255]);
        assert(((iso_ring[i%255][3]>>10)&63)==5);
        ua_event(&s,ptr,7,13,4);
        assert(posted_trb(&a->pipe,k)!=ptr&&channel_pending(c)==a->pipe.depth&&db[1]==7);
    }
    assert(sound.peak==50&&a->samples==1024*48&&a->packets==1024);
    assert(c->end&&channel_expired(c,c->end));
    ua_event(&s,posted_trb(&a->pipe,0),7,13,101);
    assert(a->finished&&a->error&&channel_pending(c)==a->pipe.depth-1);
    ua_disconnect(&s);
    assert(!sound.listening&&!sound.peak&&sound.channels[1].muted&&!sound_usb(1));
}
static void playback(unsigned channels){
    struct UsbAudio state={0};
    XHost host={.db=(UINT8*)db};
    XSlot s={.host=&host,.slot=1,.audio=&state,.ready=1,.tx={.p=iso_ring,.cycle=1,.ep=6,.kind=USB_PIPE_ISO}};
    UsbPcm *a=state.stream;
    a->fmt=(AudioFormat){.alt=1,.channels=channels,.packet=96*channels,.ep=6};
    a->pipe=(IsoPipe){.dma=dma,.ring=&s.tx,.configured=1,.ep=6};
    iso_layout(&a->pipe,a->fmt.packet);
    a->active=1;
    unsigned depth=a->pipe.depth,packets=(PCM_FRAMES+47)/48;
    for(unsigned i=0;i<depth;i++)assert(ua_fill(a,i));
    assert(iso_arm(&s,&a->pipe));
    for(unsigned i=0;i<packets;i++){
        unsigned k=i%depth,remaining=packets-i-1;
        int16_t expected[96];
        pcm_ping(expected,48*i,48,channels,sound.channels[0].level);
        assert(!memcmp(expected,iso_buffer(&a->pipe,k),96*channels));
        UINT64 ptr=posted_trb(&a->pipe,k);
        db[1]=0;
        ua_event(&s,ptr,6,1,0);
        assert(!a->error&&a->packets==i+1&&a->finished==!remaining);
        assert(channel_pending(ua_channel(a))==(remaining<depth?remaining:depth));
        assert(db[1]==(remaining<depth?0u:6u)); // No doorbell while draining.
    }
    assert(!channel_busy(ua_channel(a)));
}
int main(void){
    formats();capture();playback(1);playback(2);
    puts("PASS USB audio formats, capture DMA wrap, short packets, peak, disconnect and playback drain");
}
