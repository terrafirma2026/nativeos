#include "session.h"
#include "codec.h"
#include "inventory.h"
#include "stream.h"
// GCAP describes all stream descriptors in order. A controller reset
// would also disturb a bidirectional engine that Native never selects.
static int ha_streams_idle(unsigned cap){
    unsigned count=(cap>>12)+((cap>>8)&15)+((cap>>3)&31);
    if(count>30)return 0;
    for(unsigned i=0;i<count;i++)if(HA8(128+32*i)&2)return 0;
    return 1;
}
static __attribute__((cold)) int ha_activate(void){
    hd.regs=device_mapping(hd.dev,0,4096,1);
    if(!hd.regs||!device_dma_ready()){sound.status="Audio registers unavailable";return 0;}
    unsigned cap=HA16(0);
    if(cap==65535||!(cap&0xf000)){sound.status="No playback streams";return 0;}
    hd.stream[0]=(cap>>8)&15;
    if((HA8(0x4c)&2)||(HA8(0x5c)&2)){sound.status="Controller in use";return 0;}
    if(!ha_streams_idle(cap)){sound.status="Stream busy";return 0;}
    HA32(0x20)=0;
    HA32(8)&=~1u;if(!ha_wait(8,1,0))goto failed;
    io_delay(ticks_ms(1));HA32(8)|=1;if(!ha_wait(8,1,1))goto failed;
    io_delay(ticks_ms(2));
    UINT32 mask=HA16(14)&0x7fff;
    if(!mask){sound.status="No codec found";return 0;}
    hd.codec=(void *)(UINTN)pages_get((sizeof(HDCodec)+4095)/4096,0);
    if(!hd.codec)goto failed;
    hd.deadline=ticks()+ticks_ms(250);
    int found=ha_discover(mask);
    hd.deadline=0;
    if(!found){sound.status="No supported analog path";hd.fault=1;return 0;}
    if(!hd.stream[0])hd.codec->ports[1]=0;
    hd.dma=dma_pages(hd.dev->key,HA_PAGES);
    if(!hd.dma)goto failed;
    for(unsigned i=0;i<HA_PAGES;i++){
        zero(hd.dma+i*4096,4096);
        if(io_checkpoint&&i+1<HA_PAGES)io_checkpoint(&hd);
    }
    pci_write16(hd.dev->key,4,pci_read(hd.dev->key,4)|6);
    if((pci_read(hd.dev->key,4)&6)!=6)goto failed;
    if(!device_irq_start(hd.dev,VECTOR_AUDIO,1,&hd.irq)){
        hd.fault=1;sound.status="HD Audio interrupt unavailable";return 0;
    }
    for(unsigned in=0;in<2;in++)
        for(unsigned j=0;j<hd.codec->ports[in];j++)
            sound_add(in,hd.codec->labels[in][j],NULL,j);
    hd.started=1;
    sound.status=hd.irq==IRQ_MSIX?"48 kHz stereo   /   DMA + MSI-X":
                 "48 kHz stereo   /   DMA + MSI";
    return 1;
failed:
    hd.fault=1;sound.status="HD Audio initialization failed";return 0;
}
// The existing control mutex serializes activation and teardown. Keep
// the HDA reason separate from the currently selected USB route's text.
static int ha_initialize(void){
    if(hd.started||!hd.dev||hd.fault||audio_closing)return hd.started&&!hd.fault&&!audio_closing;
    ha_state.starting=1;
    int ok=ha_activate();
    ha_state.error=ok?NULL:sound.status;
    ha_state.starting=0;
    return ok;
}
static int ha_init(void){
    io_lock(&audio_control);
    int ok=!audio_closing&&ha_initialize();
    if(sound_pending)sound_restore();
    io_unlock(&audio_control);
    return ok;
}
#undef HA8
#undef HA16
#undef HA32
