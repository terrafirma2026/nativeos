// Reuse the analog graph seen on the Dell without accessing PCI or the mic.
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include "native.c"
static unsigned slices;
static void codec_turn(void *owner){
    assert(owner==&hd&&audio_busy());
    slices++;
}
static void stream_test(void){
    static uint32_t regs[1024],dma[HA_PAGES*1024];
    hd.regs=(UINT8*)regs;hd.dma=(UINT8*)dma;
    hd.started=1;hd.stream[0]=1;hz=1000;
    unsigned out=ha_sd(0),in=ha_sd(1);
    assert(ha_streams_idle(0x1108)&&!ha_streams_idle(0xff08));
    hd.regs[128+32*2]=2;
    assert(!ha_streams_idle(0x1108)&&ha_streams_idle(0x1100));
    EngineChannel *play=hd.channel,*mic=play+1;
    uint32_t first=channel_begin(play,100);
    assert(first&&channel_begin(mic,0));
    sound.playing=sound.listening=1;
    hd.next=115;hd.regs[out]=hd.regs[in]=2;
    assert(ha_delay(97,50)==3&&ha_delay(97,1)==1);
    assert(audio_ready()&&audio_delay(97,50)==3);
    // BCIS reports a filled FIFO, with one millisecond still to play.
    hd.regs[out+3]=4;regs[(out+4)/4]=HA_PCM-192;audio_irqs++;
    ha_progress(98);
    assert(!hd.complete&&ha_delay(98,5)==1&&hd.regs[out]==2&&channel_live(play));
    // A completion at the deadline wins. Capture keeps its own ring.
    hd.regs[out+3]=0;hd.regs[in+3]=4;
    regs[(out+4)/4]=HA_PCM;regs[(in+4)/4]=HA_HALF;
    ((int16_t *)(hd.dma+HA_IN))[0]=INT16_MIN;
    ha_progress(100);
    assert(hd.complete==1&&hd.stopping==1&&!hd.regs[out]&&hd.regs[in]==2);
    assert(channel_draining(play)&&!channel_begin(play,200)&&channel_live(mic));
    assert(hd.captures==1&&sound.peak==100);
    hd.regs[out+3]=4;regs[(in+4)/4]=HA_CAPTURE;audio_irqs++;
    ha_progress(101); // late playback IRQ cannot double count the tail
    assert(hd.captures==2&&!sound.peak);
    assert(hd.complete==1&&ha_stop(0)&&!channel_busy(play)&&ha_active());
    assert(channel_begin(play,110)&&!channel_active(play,first));
    sound.playing=1;hd.regs[out]=2;hd.regs[in+3]=hd.regs[out+3]=0;regs[(out+4)/4]=0;
    ha_progress(110);
    assert(hd.complete==1&&channel_draining(play)&&!strcmp(sound.status,"Output timeout"));
    hd.regs[in+3]=0x10;audio_irqs++;ha_progress(111);
    assert(hd.stopping==3&&!ha_active()&&channel_draining(mic));
    ha_quiesce();
    assert(!channel_busy(mic)&&!channel_busy(play)&&!hd.stopping);
    assert(!sound.peak&&!sound.listening&&!sound.playing&&!dma[HA_IN/4]);
    puts("PASS independent HDA rings, deadline ordering, stale IRQ and confirmed stop");
}
int main(void){
    static HDCodec codec;
    hd.codec=&codec;
    HDNode *n=codec.node;
    n[8]=(HDNode){.caps=0x10051b,.count=1,.link={0x23}};
    n[0x23]=(HDNode){.caps=0x20010b,.count=7,.link={0x18,0x19,0x1a,0x1b,0x1d,0xb,0x12}};
    n[0x19]=n[0x1a]=(HDNode){.caps=0x40048b,.config=0x411111f0,.pin=0x3724};
    ha_ports(2,0x24,10,"Microphone");
    assert(!codec.ports[1]);
    codec.combo=1;
    ha_ports(2,0x24,10,"Microphone");
    assert(codec.ports[1]==2&&sound.channels[1].muted);
    for(unsigned i=0;i<2;i++){
        HDRoute *r=&codec.routes[1][i];
        assert(r->count==3&&r->node[0]==8&&r->node[2]==0x19+i&&r->sel[1]==1+i);
    }
    n[0x23].link[0]=0x23;n[0x23].count=1;
    HDRoute r={0};unsigned budget=100;
    assert(!ha_path(&r,8,0x19,0,&budget));
    static int16_t samples[16384];
    static int16_t sliced[16384];
    io_lock(&audio_control);
    io_checkpoint=codec_turn;
    hd.stopping=1;
    assert(audio_delay(0,123)==123);
    int prev=-1;
    for(unsigned v=0;v<=100;v+=10){
        pcm_ping(samples,0,PCM_FRAMES,2,v);
        slices=0;
        ha_output(sliced,v);
        assert(slices==PCM_FRAMES/HA_SLICE-1);
        assert(!memcmp(samples,sliced,sizeof samples));
        for(int i=0;i<16384;i+=4096)assert(ha_peak(samples+i)==pcm_peak(samples+i,4096));
        int peak=0;
        for(unsigned i=0;i<16384;i+=2){
            assert(samples[i]==samples[i+1]);
            int mag=samples[i]<0?-samples[i]:samples[i];
            if(mag>peak)peak=mag;
        }
        assert(peak>prev&&peak<=16384&&(v||!peak));
        assert(!samples[0]&&!samples[16383]);prev=peak;
    }
    io_checkpoint=NULL;
    io_unlock(&audio_control);
    assert(!audio_busy()&&!audio_delay(0,123));
    hd.stopping=0;
    assert(!audio_ready()&&audio_delay(0,123)==123);
    sliced[4095]=INT16_MIN;
    assert(ha_peak(sliced)==100);
    stream_test();
    puts("PASS sliced HDA playback and peak match full buffers, full-scale last sample");
    puts("PASS Dell mic selectors, cycle rejection, stereo envelope and volume scaling");
}
