// The real discovery and inventory path runs here without PCI or MMIO.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "native.c"

static void check(unsigned slot,unsigned status,const char *reason){
    PciInfo p=hw_pci(slot);
    assert(p.status==status&&p.reason==reason);
    unsigned char text[256]={0};
    Report r={text,0,sizeof text-1};
    hda_pci_line(&r,slot);
    assert(strstr((char*)text,device_pci_status(p.status)));
    if(p.driver)assert(strstr((char*)text,p.driver));
    if(p.reason)assert(strstr((char*)text,p.reason));
}
static unsigned slice;
static HaFilter replacement;
static void swap_filter(void *owner){
    assert(owner==&hd);
    if(!slice++)ha_filter=replacement;
}
static void close_audio(void *owner){
    assert(owner==&hd);
    audio_closing=1;
}
static void order_test(void){
    uint8_t p[]={'N','H','A','F','0','1','\r','\n',3,1,64,0,1,3,6,0,3,2,64,0};
    HaFilter f;
    assert(ha_filter_decode(&f,p,sizeof p));
    // Gain then ramp on speakers, ramp then gain on headphones.
    int16_t a[]={7,7},b[]={7,7};
    ha_filter_slice(f.pin[0],a,20,1,PCM_FRAMES);
    ha_filter_slice(f.pin[1],b,20,1,PCM_FRAMES);
    assert(!a[0]&&!a[1]&&b[0]==1&&b[1]==1);
    HaFilter saved=f;
    p[17]=3; // duplicate speaker gain
    assert(!ha_filter_decode(&f,p,sizeof p)&&!memcmp(&saved,&f,sizeof f));
    p[17]=2;p[19]=1;
    assert(!ha_filter_decode(&f,p,sizeof p)&&!memcmp(&saved,&f,sizeof f));
}
int main(void){
    order_test();
    const uint32_t ids[]={0xa2f08086,0x26688086,0x293e8086,0x12348086,0xa2f010ec};
    const uint32_t classes[]={0x04030000,0x04030100,0x02000000};
    for(unsigned i=0;i<5;i++)for(unsigned c=0;c<3;c++)for(unsigned rev=0;rev<256;rev++){
        NdPciId k={ids[i],classes[c]|rev};
        device_count=1;
        devices[0]=(Device){.id=k.id,.class_rev=k.class_rev};
        hd.dev=NULL;
        pci_index();audio_probe();
        assert((hd.dev!=NULL)==(i<3&&!c));
        assert(!hd.started&&!hd.dma&&!hd.regs);
    }
    NdPciId id={ids[0],classes[0]|7};
    NdPciRule exact={id.id,id.class_rev,~0u};
    NdAdapter list[]={pci_adapters[0],pci_adapters[0],{&exact,1,"Exact",NULL}};
    assert(nd_choose(list,2,id)==ND_AMBIGUOUS&&nd_choose(list,3,id)==3);
    list[0]=list[2];assert(nd_choose(list,2,id)==1&&nd_choose(list,3,id)==ND_AMBIGUOUS);
    // A broad rule first in the same adapter cannot hide a later exact match.
    NdPciRule both[]={hda_rules[0],exact};
    list[0]=(NdAdapter){both,2,"Combined",NULL};
    assert(nd_choose(list,2,id)==1&&nd_choose(list,3,id)==ND_AMBIGUOUS);
    hd.dev=NULL;
    device_count=3;
    devices[0]=(Device){.key=0x80000800,.id=ids[4],.class_rev=classes[0]};
    devices[1]=(Device){.key=0x80001000,.id=ids[0],.class_rev=classes[0]};
    devices[2]=(Device){.key=0x80001800,.id=ids[1],.class_rev=classes[0]};
    pci_index();audio_probe();
    assert(hd.dev==devices+1&&!hd.regs&&!hd.dma&&!hd.started&&!hd.codec&&!hd.verbs);
    assert(!sound.playing&&!sound.listening);
    unsigned generation=hw_pci(1).generation;
    audio_probe();
    assert(generation&&generation==hw_pci(1).generation);
    assert(hw_pci(0).status==DEVICE_UNBOUND&&!hw_pci(0).driver);
    assert(hw_pci(2).status==DEVICE_UNBOUND&&!hw_pci(2).generation);
    check(1,DEVICE_DETECTED,NULL);
    assert(hw_pci(1).store_row==STORE_FILTER+1&&!hw_pci(2).store_row);
    unsigned char report[512]={0};Report r={report,0,sizeof report-1};
    hardware.pci_incomplete=1;
    hda_inventory_report(&r);
    assert(strstr((char*)report,"Intel HD Audio | Detected")&&
           strstr((char*)report,"Unsupported controller")&&strstr((char*)report,"inventory truncated"));
    assert(!hd.started&&!hd.regs&&!hd.dma&&!hd.verbs);
    ha_state.starting=1;check(1,DEVICE_STARTING,NULL);ha_state.starting=0;
    ha_state.error="No codec found";sound.status="USB audio disconnected";
    check(1,DEVICE_FAILED,ha_state.error);ha_state.error=NULL;
    hd.started=1;check(1,DEVICE_READY,NULL);
    ha_state.draining=1;check(1,DEVICE_DRAINING,NULL);ha_state.draining=0;
    ha_state.stopped=1;check(1,DEVICE_STOPPED,NULL);
    uint8_t profile[HA_PROFILE_BYTES]={
        'N','H','A','2','5','5','v','1',0x86,0x80,0xf0,0xa2,0,0,3,4,
        0x28,0x10,0xa3,7,0x55,2,0xec,0x10,30,20
    };
    assert(ha_profile_valid(profile,sizeof profile)&&!ha_profile_valid(profile,sizeof profile-1));
    for(unsigned i=0;i<sizeof profile;i++){
        profile[i]^=1;assert(!ha_profile_valid(profile,sizeof profile));profile[i]^=1;
    }
    static HDCodec codec;
    codec.id=0x10ec0255;codec.combo=1;codec.ports[0]=1;hd.codec=&codec;
    HDRoute *out=&codec.routes[0][0];out->count=1;out->node[0]=0x14;
    SoundChannel preview={.count=1,.level=85};
    assert(ha_preview_level(&preview)==85);
    ha_profile_set(profile,sizeof profile);
    assert(ha_preview_level(&preview)==30);
    out->node[0]=0x21;assert(ha_preview_level(&preview)==20);
    preview.level=10;assert(ha_preview_level(&preview)==10);preview.level=85;
    out->node[0]=0x1b;assert(ha_preview_level(&preview)==85);out->node[0]=0x21;
    codec.combo=0;assert(ha_preview_level(&preview)==85);codec.combo=1;
    codec.id++;assert(ha_preview_level(&preview)==85);codec.id--;
    hd.dev->id=ids[1];assert(ha_preview_level(&preview)==85);hd.dev->id=ids[0];
    hd.dev->class_rev=classes[1];assert(ha_preview_level(&preview)==85);hd.dev->class_rev=classes[0];
    preview.ports[0].usb=(void *)&preview;assert(ha_preview_level(&preview)==85);preview.ports[0].usb=NULL;
    profile[24]=20;profile[25]=15;ha_profile_set(profile,sizeof profile);
    assert(ha_preview_level(&preview)==15);
    uint8_t program[]={'N','H','A','F','0','1','\r','\n',1,1,9,0,1,2,10,0,2,3,9,0};
    ha_state.stopped=0;
    assert(ha_filter_decode(&ha_filter,program,sizeof program)&&ha_filter_bound());
    assert(strstr(hw_pci(1).driver,"HDA Filter")&&hw_pci(2).status==DEVICE_UNBOUND);
    assert(ha_preview_filter(&preview).in==10);
    out->node[0]=0x14;assert(ha_preview_filter(&preview).in==9);
    out->node[0]=0x1b;assert(!ha_filter_enabled(ha_preview_filter(&preview)));out->node[0]=0x21;
    preview.ports[0].usb=(void *)&preview;
    assert(!ha_filter_enabled(ha_preview_filter(&preview)));preview.ports[0].usb=NULL;
    codec.combo=0;
    assert(!ha_filter_bound()&&!strstr(hw_pci(1).driver,"HDA Filter")&&!hw_pci(1).store_row);
    codec.combo=1;
    hd.fault=1;assert(!ha_filter_bound());hd.fault=0;
    hd.dev->id=ids[1];assert(!ha_filter_bound());hd.dev->id=ids[0];
    ha_state.draining=1;assert(!ha_filter_bound());ha_state.draining=0;
    ha_state.starting=1;assert(!ha_filter_bound());ha_state.starting=0;
    ha_state.stopped=1;assert(!ha_filter_bound());ha_state.stopped=0;
    pci_adapters[ND_HDA].selected=devices+2;assert(!ha_filter_bound());
    pci_adapters[ND_HDA].selected=hd.dev;
    sound.channels[0]=preview;
    static int16_t filtered[PCM_FRAMES*2],raw[PCM_FRAMES*2];
    pcm_ping(raw,0,PCM_FRAMES,2,15);
    ha_output(filtered,ha_preview_level(&preview));
    unsigned quieter=0;
    for(unsigned i=0;i<PCM_FRAMES;i++){
        int expected=raw[2*i];
        if(i<1024)expected=expected*(int)i>>10;
        if(i>=PCM_FRAMES-512)expected=expected*(int)(PCM_FRAMES-1-i)>>9;
        assert(filtered[2*i]==expected&&filtered[2*i+1]==expected);
        quieter+=expected!=raw[2*i];
    }
    assert(quieter>128);
    uint8_t gain[]={'N','H','A','F','0','1','\r','\n',3,3,64,0};
    // Replace, then unload the signed program while preparation is suspended.
    // An in-flight preview must retain its exact samples across both changes.
    static int16_t active[PCM_FRAMES*2];
    assert(ha_filter_decode(&replacement,gain,sizeof gain));
    io_checkpoint=swap_filter;
    ha_output(active,ha_preview_level(&preview));
    assert(slice==PCM_FRAMES/HA_SLICE-1&&!memcmp(active,filtered,sizeof active));
    assert(ha_filter_bound()&&ha_filter.pin[0].gain==64);
    slice=0;replacement=(HaFilter){0};
    ha_output(filtered,ha_preview_level(&preview));
    assert(!ha_filter_bound()&&slice==PCM_FRAMES/HA_SLICE-1);
    for(unsigned i=0;i<PCM_FRAMES*2;i++)assert(filtered[i]==(raw[i]>>1));
    io_checkpoint=NULL;
    ha_output(filtered,ha_preview_level(&preview));
    assert(!memcmp(filtered,raw,sizeof raw));
    assert(ha_filter_decode(&ha_filter,gain,sizeof gain));
    for(unsigned i=0;i<sizeof gain;i++)assert(!ha_filter_decode(NULL,gain,i));
    gain[10]=128;
    assert(!ha_filter_decode(&ha_filter,gain,sizeof gain)&&ha_filter.pin[0].gain==64);
    // Model a shutdown while ha_start owns the controller. It must return
    // before enabling DMA, installing descriptors or issuing codec verbs.
    static uint32_t regs[1024],dma[HA_PAGES*1024];
    hd.regs=(UINT8*)regs;hd.dma=(UINT8*)dma;
    hd.regs[ha_sd(0)]=2;
    assert(!ha_start(0)&&hd.regs[ha_sd(0)]==2&&!channel_busy(hd.channel));
    hd.regs[ha_sd(0)]=0;
    io_checkpoint=close_audio;
    assert(!ha_start(0)&&audio_closing&&!ha_filter_bound());
    assert(!channel_busy(hd.channel));
    assert(!hd.regs[ha_sd(0)]&&!regs[(ha_sd(0)+24)/4]&&!hd.verbs&&!sound.playing);
    io_checkpoint=NULL;
    hd.regs=NULL;hd.dma=NULL;
    assert(!ha_start(0)); // refused before accessing a retired mapping
    audio_closing=0;
    assert(ha_filter_bound());
    puts("PASS ordered HDA bytecode, rejected replacements, live swap, unload and shutdown during preparation");
    ha_profile_set(NULL,0);assert(ha_preview_level(&preview)==85);
    assert(!ha_filter_bound());
    ha_output(filtered,15);assert(!memcmp(filtered,raw,sizeof raw));
    puts("PASS HDA filter binds only to matching Dell output, filters preview PCM, detaches on profile loss");
    assert(!hd.dma&&!hd.verbs&&!hd.regs&&!sound.playing&&!sound.listening);
    puts("PASS ALC255 profile caps matching pins only, rejects unknown bytes and never enables hardware");
    puts("PASS 3840 HDA IDs, exact revision priority, ambiguous match rejection and inventory without activation");
    puts("PASS Device Manager and console use one binding, lifecycle, error and truncation state");
}
