static unsigned display_irq;
static volatile uint32_t mail[64] __attribute__((aligned(256)));
static void cache_mail(int clean){
    pi_dma_sync(mail,sizeof mail,clean?PI_TX:PI_RX_COMPLETE);
}
static int property(const uint32_t *data,unsigned words){
    if(!hw.mbox||words>64)return 0;
    for(unsigned i=0;i<words;i++)mail[i]=data[i];
    mail[0]=words*4;
    uint32_t request=(uint32_t)(uintptr_t)mail|8;
    uint64_t end=arm_ticks()+hz;
    cache_mail(1);
    while(read32(hw.mbox+0x38)&0x80000000)if(arm_ticks()>=end)return 0;
    write32(hw.mbox+0x20,request);
    while(arm_ticks()<end){
        if(read32(hw.mbox+0x18)&0x40000000)continue;
        if(read32(hw.mbox)!=request)continue;
        cache_mail(0);
        return mail[1]==0x80000000;
    }
    return 0;
}
static Display framebuffer(void){
    unsigned w=1280,h=720;
    const uint32_t mode[]={0,0,0x40003,8,0,0,0,0x60001,4,0,0,0};
    int ok=property(mode,sizeof mode/4);
    hw.dma_mask&=ok&&mail[9]==0x80000004?mail[10]:0;
    if(ok&&display_geometry(mail[5],mail[6],mail[5],UINT64_MAX)){
        w=mail[5];h=mail[6];
    }
    const uint32_t request[]={0,0,
        0x48003,8,8,w,h,0x48004,8,8,w,h,0x48009,8,8,0,0,
        0x48005,4,4,32,0x48006,4,4,0,0x40001,8,4,4096,0,0x40008,4,0,0,0};
    if(property(request,sizeof request/4)&&mail[20]==32&&!(mail[33]&3)
       &&display_geometry(mail[5],mail[6],mail[33]/4,mail[29])){
        uintptr_t fb=mail[28]&0x3fffffff;
        if(fb>=0x4000000&&fb+mail[29]<=0x40000000)
            return (Display){(uint32_t *)fb,mail[5],mail[6],mail[33]/4,mail[24]==1};
    }
    arm_log("No framebuffer, using offscreen desktop\n");
    static uint32_t headless[1024*768];
    return (Display){headless,1024,768,1024,0};
}
// Firmware and the board description must both grant the channel.
volatile uint32_t *pi_display_channel(void){
    if(!hw.dma||!hw.cpu||!hw.gic)return NULL;
    while(hw.dma_mask){
        unsigned i=__builtin_ctz(hw.dma_mask);
        hw.dma_mask&=hw.dma_mask-1;
        volatile uint32_t *r=(void *)(hw.dma+256*i);
        if((r[0]&0xc00001f7)||r[1]||(r[8]&0x10000007))continue;
        display_irq=hw.dma_irq[i];
        if(!gic_route(display_irq,1)){display_irq=0;continue;}
        device("Framebuffer DMA",(uintptr_t)r,0x080100,display_irq,"BCM2711");
        return r;
    }
    return NULL;
}
