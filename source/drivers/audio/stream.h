// One 48 kHz, 16-bit stereo stream in each direction. Reuse the DMA
// allocation until reset, even after a device timeout.
enum { HA_PAGES=14, HA_OUT=4096, HA_SILENCE=9*4096, HA_IN=10*4096 };
enum { HA_HALF=8192, HA_CAPTURE=2*HA_HALF, HA_PLAY=32*4096, HA_PCM=PCM_FRAMES*4 };
_Static_assert(HA_PCM==HA_SILENCE-HA_OUT&&HA_IN+HA_CAPTURE==4096*HA_PAGES,"HDA ring bounds");
#include "profile.h"
#include "filter.h"
static inline int ha_stream_ready(void){
    return hd.started&&hd.dev&&hd.dev==pci_adapters[ND_HDA].selected&&hd.codec&&
           !hd.fault&&!audio_closing&&!ha_state.starting&&!ha_state.stopped&&
           !ha_state.draining&&!ha_state.error;
}
static inline int ha_filter_bound(void){
    return ha_filter_loaded()&&ha_caps.speakers&&ha_stream_ready()&&
           ha_profile_target(hd.dev->id,hd.dev->class_rev,hd.codec->id,hd.codec->combo);
}
static inline unsigned ha_preview_pin(const SoundChannel *ch){
    if(!hd.started||hd.fault||!hd.dev||!hd.codec||ch->selected>=ch->count)return 0;
    const SoundPort *port=ch->ports+ch->selected;
    if(port->usb||port->route>=hd.codec->ports[0]||port->route>=HA_PORTS)return 0;
    const HDRoute *r=hd.codec->routes[0]+port->route;
    return r->count?r->node[0]:0;
}
static inline unsigned ha_preview_level(const SoundChannel *ch){
    unsigned pin=ha_preview_pin(ch);
    if(!pin)return ch->level;
    return ha_profile_level(hd.dev->id,hd.dev->class_rev,hd.codec->id,hd.codec->combo,pin,ch->level);
}
static inline HaEnvelope ha_preview_filter(const SoundChannel *ch){
    unsigned pin=ha_filter_bound()?ha_preview_pin(ch):0;
    return pin==0x14?ha_filter.pin[0]:pin==0x21?ha_filter.pin[1]:(HaEnvelope){0};
}
static inline const char *ha_profile_status(void){
    if(!hd.dev||hd.dev->id!=0xa2f08086||hd.fault)return "No matching controller";
    if(!hd.started||!hd.codec)return "Open Sound to detect the codec";
    if(!ha_profile_target(hd.dev->id,hd.dev->class_rev,hd.codec->id,hd.codec->combo))
        return "No matching Dell ALC255 wiring";
    if(!ha_caps.speakers)return "Compatible Dell audio controller";
    return ha_caps.speakers==30?"Preview caps   /   Speakers 30%, headphones 20%":
                                 "Preview caps   /   Speakers 20%, headphones 15%";
}
// Prepare the samples directly in the DMA area before enabling DMA.
// Capture reads a live DMA half and only dispatches timer callbacks.
enum { HA_SLICE=256 };
_Static_assert(PCM_FRAMES%HA_SLICE==0&&4096%HA_SLICE==0,"whole audio slices");
static inline void ha_checkpoint(void){
    if(timers.head)timer_dispatch(ticks());
}
static void ha_output(int16_t *dst,unsigned level){
    HaEnvelope filter=ha_preview_filter(sound.channels);
    for(unsigned i=0;i<PCM_FRAMES;i+=HA_SLICE){
        pcm_ping(dst+2*i,i,HA_SLICE,2,level);
        if(ha_filter_enabled(filter))ha_filter_slice(filter,dst+2*i,i,HA_SLICE,PCM_FRAMES);
        if(io_checkpoint&&i+HA_SLICE<PCM_FRAMES)io_checkpoint(&hd);
        else ha_checkpoint();
    }
}
static unsigned ha_peak(const volatile int16_t *src){
    unsigned peak=0;
    for(unsigned i=0;i<4096;i+=HA_SLICE){
        unsigned p=pcm_peak(src+i,HA_SLICE);
        if(p>peak)peak=p;
        ha_checkpoint();
    }
    return peak;
}
static unsigned ha_sd(unsigned in){return 128+32*hd.stream[in];}
// Each cyclic BDL is one continuous transfer. A completed buffer (even
// the last audible one) does not release the ring until RUN reads clear.
static void ha_halt(unsigned in){
    EngineChannel *c=hd.channel+in;
    channel_cancel(c,channel_ticket(c));
    HA8(ha_sd(in))=0;
}
static int ha_stop(unsigned in){
    unsigned off=ha_sd(in);
    hd.stopping&=~(1u<<in);
    HA32(0x20)&=~(1u<<hd.stream[in]);
    ha_halt(in);
    if(in){sound.listening=0;sound.peak=0;}
    else sound.playing=0;
    if(!ha_wait(off,2,0)){hd.fault=1;return 0;}
    HA8(off+3)=0x1c;
    channel_quiesce(hd.channel+in);
    if(in)zero(hd.dma+HA_IN,HA_CAPTURE);
    if(!hd.fault)ha_route(in,0);
    return !hd.fault;
}
static void ha_descriptor(UINT32 *p,UINT8 *addr,unsigned bytes,int irq){
    p[0]=(UINTN)addr;p[1]=0;p[2]=bytes;p[3]=irq;
}
static int ha_start(unsigned in){
    SoundChannel *ch=&sound.channels[in];
    if(!ch->count||ch->muted||!ch->level||!ha_stream_ready())return 0;
    EngineChannel *c=hd.channel+in;
    unsigned off=ha_sd(in);
    // HDA 1.0a Â§3.3.35 requires RUN clear before asserting SRST.
    if(channel_busy(c)||(HA8(off)&2))return 0;
    HA8(off)=1;if(!ha_wait(off,1,1))return 0;
    HA8(off)=0;if(!ha_wait(off,1,0))return 0;
    UINT32 *bdl=(void *)(hd.dma+in*512);
    if(in){
        for(unsigned i=0;i<2;i++)ha_descriptor(bdl+4*i,hd.dma+HA_IN+HA_HALF*i,HA_HALF,1);
    }else{
        ha_output((int16_t*)(hd.dma+HA_OUT),ha_preview_level(ch));
        for(unsigned i=0;i<8;i++)ha_descriptor(bdl+4*i,hd.dma+HA_OUT+4096*i,4096,i==7);
        // Silent tail gives the event loop time to stop before wraparound.
        for(unsigned i=8;i<32;i++)ha_descriptor(bdl+4*i,hd.dma+HA_SILENCE,4096,0);
    }
    // audio_quiesce publishes audio_closing before waiting for our mutex.
    // A shutdown during PCM preparation must never submit a new DMA stream.
    if(!ha_stream_ready())return 0;
    ha_route(in,1);
    if(hd.fault)return 0;
    if(audio_closing||!channel_begin(c,in?0:channel_deadline(ticks(),ticks_ms(250)))){
        ha_route(in,0);return 0;
    }
    HA32(off+24)=(UINTN)bdl;HA32(off+28)=0;
    HA32(off+8)=in?HA_CAPTURE:HA_PLAY;
    HA16(off+12)=in?1:31;
    HA16(off+18)=HD_FORMAT;
    HA8(off+2)=(in+1)<<4;
    HA8(off+3)=0x1c;
    HA32(0x20)|=0x80000000u|(1u<<hd.stream[in]);
    dma_publish8(&HA8(off),0x1e);
    if(!ha_wait(off,2,2)){ha_stop(in);return 0;}
    if(in)sound.listening=1;
    else sound.playing=1;
    if(!in)hd.next=0;
    return 1;
}
static inline int ha_active(void){
    return channel_live(hd.channel)||channel_live(hd.channel+1);
}
// Capture and acknowledge without issuing codec commands. A completed
// stream stops DMA immediately. The control owner retires the route.
static void ha_progress(UINT64 now){
    UINT64 irq=audio_irqs;
    if(irq==hd.seen&&(!hd.next||tick_before(now,hd.next))&&!channel_expired(hd.channel,now))return;
    hd.seen=irq;
    if(hd.next&&!tick_before(now,hd.next))hd.next=0;
    for(unsigned in=0;in<2;in++){
        if(!channel_live(hd.channel+in))continue;
        unsigned off=ha_sd(in),status=HA8(off+3)&0x1c,pos=HA32(off+4);
        if(status)HA8(off+3)=status;
        if((status&0x18)||pos>(in?HA_CAPTURE:HA_PLAY)){
            sound.status="Audio DMA error";
            if(in)sound.channels[1].muted=1;
        }else if(!in){
            // HDA 1.0a Â§Â§3.3.36-37. Output BCIS means the last byte
            // reached the FIFO. Only LPIB proves it crossed the link.
            if(pos>=HA_PCM)hd.complete++;
            else if(channel_expired(hd.channel,now))sound.status="Output timeout";
            else{
                if(status&4){
                    UINT64 drain=channel_deadline(now,ticks_for(hz,HA_PCM-pos,48000*4));
                    if(!hd.next||tick_before(drain,hd.next))hd.next=drain;
                }
                continue;
            }
        }else{
            if(!(status&4))continue;
            // LPIB can equal the cyclic buffer length at wrap. The
            // completed half is then the second one, as at offset zero.
            volatile int16_t *data=(void *)(hd.dma+HA_IN+((pos&HA_HALF)?0:HA_HALF));
            hd.captures++;
            sound.peak=ha_peak(data);
            continue;
        }
        ha_halt(in);hd.stopping|=1u<<in;
    }
}
static UINT64 ha_delay(UINT64 now,UINT64 delay){
    if(audio_irqs!=hd.seen)return 0;
    Engine turn={now,delay};
    if(hd.next)engine_due(&turn,hd.next);
    channel_due(hd.channel,&turn);
    return turn.delay;
}
static void ha_quiesce(void){
    if(!hd.started)return;
    ha_state.draining=1;
    if(channel_busy(hd.channel+1))ha_stop(1);
    if(channel_busy(hd.channel))ha_stop(0);
    HA32(0x20)=0;
    if(!irq_stop(hd.dev,&hd.irq,NULL))hd.fault=1;
    ha_state.draining=0;
    ha_state.stopped=1;
}
