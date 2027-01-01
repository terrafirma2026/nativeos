// Native page admission and pixel writes with simulated RK register banks.
#include "core/memory/pages.h"
#include "display/span.h"
static _Alignas(4096) uint8_t scanout[ARM_DMA_END-ARM_DMA_BASE];
static int cache_dma(const void *p,uint64_t bytes,int strict){
    uintptr_t offset=(uintptr_t)p-(uintptr_t)scanout;
    return offset<sizeof scanout&&bytes<=sizeof scanout-offset;
}
#include "core/memory/dma_pages.h"

static void vop_mode(unsigned output,unsigned vp,unsigned win,unsigned w,unsigned h,unsigned fmt){
    memset(arm_ports,0,sizeof arm_ports);
    memset(display_regs,0,sizeof display_regs);
    video_writes=video_reads=0;
    display_regs[1]=0x40176786;
    display_regs[0x28/4]=(8u<<(2*output))|(vp<<(16+2*output));
    display_regs[0x608/4]=vp<<(24+2*win);
    const unsigned layers[]={2,3,6,7};
    display_regs[0x604/4]=layers[win];
    uint32_t *t=display_regs+(0xc00+vp*256)/4;
    t[0x4c/4]=(160u<<16)|(w+160);
    t[0x54/4]=(25u<<16)|(h+25);
    uint32_t *p=display_regs+(0x1800+win*512)/4;
    p[0x10/4]=1|(fmt<<1)|(1u<<14);
    p[0x20/4]=p[0x24/4]=(w-1)|((h-1)<<16);
}
static void vop_reject(void){
    uint64_t before=available;
    Display out={0};
    board_video(&out,dma_pages);
    assert(!out.pixels&&!video_writes&&available==before);
}
static void check_vop(const void *dt){
    rk_resources(dt);
    vop_discover(dt);
    assert(vop.base==0xfdd90000&&rk.cru==0xfd7c0000&&rk.pmu==0xfd8d8000);
    vop_mode(0,0,0,1920,1080,0);
    vop_reject();
    pmu[0x290/4]=0x50000;
    pmu[0x120/4]=1u<<13;vop_reject();pmu[0x120/4]=0;
    cru[0x8d0/4]=1u<<8;vop_reject();cru[0x8d0/4]=0;
    assert(!video_reads);
    unsigned reject[]={0x7e04,0x7f04,0x34,0xc00,0x1810,0x1824,0x1840,0x604,0x608,0,4};
    unsigned flags[]={1,2,128,128,8,32,1,2,1u<<24,1,1};
    for(unsigned j=0;j<sizeof reject/sizeof *reject;j++){
        display_regs[reject[j]/4]^=flags[j];
        vop_reject();
        display_regs[reject[j]/4]^=flags[j];
    }
    vop_mode(0,0,0,4097,2160,0);vop_reject();
    vop_mode(0,0,0,640,359,0);vop_reject();
    uint64_t all=pages_get(sizeof scanout/4096,1);
    vop_mode(0,0,0,1920,1080,0);vop_reject();
    assert(all&&pages_put(all));
    for(unsigned i=0;i<4;i++){
        const unsigned widths[]={640,1366,1920,4096},heights[]={480,768,1080,2160};
        unsigned w=widths[i],h=heights[i],pitch=(w+15)&~15u;
        vop_mode(i&1,i,i,w,h,i%3);
        Display d={0};
        board_video(&d,dma_pages);
        uint32_t *p=display_regs+(0x1800+i*512)/4;
        assert(d.pixels==(void *)scanout&&d.width==w&&d.height==h&&d.pitch==pitch&&!d.red_first);
        assert(p[4]==1&&p[5]==(uintptr_t)d.pixels&&p[7]==pitch);
        assert(video_writes==4&&display_regs[0]==(0x8000u|(0x10001u<<i)));
        assert(available>=1025);
        uint32_t colors[]={0xff0000,0xff00,0xff,0x123456};
        display_write(&d,w-3,h-1,colors,NULL,4);
        display_finish();
        uint32_t *last=(uint32_t *)(uintptr_t)p[5]+(h-1)*p[7]+w-3;
        assert(last[0]==colors[0]&&last[1]==colors[1]&&last[2]==colors[2]&&last[3]==0);
        board_video(&d,dma_pages);
        assert(video_writes==4&&pages_put((uintptr_t)d.pixels));
    }
    // HDMI 1 can mirror VP0 without allocating or programming it twice.
    vop_mode(0,0,0,1920,1080,0);
    display_regs[0x28/4]|=32;
    Display a={0};
    board_video(&a,dma_pages);
    assert(video_writes==4&&a.pixels&&arm_ports[1].mode.pixels==a.pixels);
    assert(pages_put((uintptr_t)a.pixels));
    // A second, independent VP1 has separate dimensions and pitch.
    for(unsigned large=0;large<2;large++){
        vop_mode(0,0,0,large?4096:1920,large?2160:1080,0);
        display_regs[0x28/4]|=32|(1<<18);
        display_regs[0x608/4]|=1<<26;
        display_regs[0x604/4]|=3<<4;
        display_regs[0xd4c/4]=1366;display_regs[0xd54/4]=768;
        uint32_t *p=display_regs+0x1a00/4;
        p[4]=1;p[8]=p[9]=(767u<<16)|1365;
        a=(Display){0};
        board_video(&a,dma_pages);
        Display b=arm_ports[1].mode;
        assert(a.pixels&&a.pixels==arm_ports[0].mode.pixels);
        if(large)assert(!b.pixels&&video_writes==4&&available>=1024);
        else{
            assert(video_writes==8&&b.pixels&&b.pixels!=a.pixels&&b.pitch==1376&&b.height==768);
            assert(p[5]==(uintptr_t)b.pixels&&pages_put((uintptr_t)b.pixels));
        }
        assert(pages_put((uintptr_t)a.pixels));
    }
    // Same resolution alone never identifies the scanout of a given port.
    vop_mode(1,1,1,1920,1080,0);
    a=(Display){(uint32_t *)0x9000000,1920,1080,1920,0};
    uint32_t *p=display_regs+0x1a00/4;
    p[7]=1920;
    board_video(&a,dma_pages);
    assert(!arm_ports[1].mode.pixels);
    p[5]=0x9000000;p[7]=2048;
    board_video(&a,dma_pages);
    assert(!arm_ports[1].mode.pixels);
    p[7]=1920;
    board_video(&a,dma_pages);
    assert(!arm_ports[1].mode.pixels); // red and blue swapped
    p[4]=1;
    board_video(&a,dma_pages);
    assert(!video_writes&&arm_ports[1].mode.pixels==a.pixels);
    puts("PASS two VOP2 planes, clone sharing, SimpleFB identity and bounded DMA pool");
    puts("PASS VOP2 HDMI scanout, shared DMA, stride, clipping, power and IOMMU guards");
}

static void check_phy(void){
    assert(hdptx_resets==3);
    uint64_t saved=now;
    hz=1000000;
    memset(txphy,0,sizeof txphy);memset(phygrf,0,sizeof phygrf);
    // Faults at each boundary must return only the clocks and resets we took.
    cru[0x8d0/4]=0x2000;cru[0x8d4/4]=1;
    cru[0x920/4]=0x160;cru[0xb20/4]=0x20;
    pmuclk[0xa0c/4]=0xa800;pmuclk[0xa10/4]=5;
    cru[0x8f0/4]=0x800;cru[0x8f4/4]=0x85;
    for(unsigned i=0;i<2;i++){
        ddc[i].video=0;
        tx[i][0x44/4]=0x440;
        tx[i][0x968/4]=0;
        assert(hdptx_available(i));
        phygrf[i][0]=1;assert(!hdptx_available(i));phygrf[i][0]=0;
        phygrf[i][32]=8;assert(!hdptx_available(i));phygrf[i][32]=0;
    }
    tx[0][0x960/4]=1;tx[1][0xaa8/4]=1;
    for(unsigned i=0;i<2;i++){
        hdmi_level(i);
        for(unsigned j=0;j<128;j++)ddc_byte(i,j,edid[j]);
    }
    hdmi_service();
    assert(!vop.due&&!vop.work&&cru[0x920/4]==0x160&&cru[0x8f4/4]==0x85);
    tx[0][0x960/4]=tx[1][0xaa8/4]=0;
    assert(!hdptx_rate(594000)&&!hdptx_rate(148501));
    static const unsigned wait[]={20,10,10,10,400,5000};
    for(unsigned fault=0;fault<=7;fault++){
        for(unsigned i=0;i<2;i++){
            hdmi_level(i);
            for(unsigned j=0;j<128;j++)ddc_byte(i,j,edid[j]);
        }
        // Each port sees both modes. The two reserved buffers constrain the choice.
        hdmi_service();
        assert(!vop.work&&vop.due==now+20&&cru[0x920/4]==0x100);
        assert(!cru[0x8f0/4]&&!cru[0x8f4/4]&&!ddc_next);
        for(unsigned j=0;j<6;j++){
            assert(hdmi_deadline(now+hz)==now+wait[j]&&!hdmi_pending());
            now=vop.due-1;hdmi_service();
            assert(vop.due==now+1&&vop.start[0].phy.phase==j+1);
            if(j==4&&fault!=6)phygrf[0][32]=phygrf[1][32]=4;
            if(j==5){
                for(unsigned i=0;i<2;i++){
                    assert(txphy[i][0x207]==15&&txphy[i][0x61e]==10);
                    assert(txphy[i][0x31e]==2&&txphy[i][0x620]==0xa0);
                    if(fault!=7)phygrf[i][32]=14;
                }
            }
            if(j==fault)arm_ports[0].sink=arm_ports[1].sink=0;
            now++;hdmi_service();
            if(!vop.due)break;
        }
        assert(!vop.due&&!vop.work&&!vop.armed&&!video_writes);
        assert(!phygrf[0][0]&&!phygrf[1][0]&&!txphy[0][0x207]&&!txphy[1][0x207]);
        assert(cru[0x920/4]==0x160&&cru[0xb20/4]==0x20);
        assert(pmuclk[0xa0c/4]==0xa800&&pmuclk[0xa10/4]==5);
        assert(cru[0x8f0/4]==0x800&&cru[0x8f4/4]==0x85);
        phygrf[0][32]=phygrf[1][32]=0;
    }
    // A missing clock on one transmitter must not disturb the other.
    for(unsigned i=0;i<2;i++){
        hdmi_level(i);
        for(unsigned j=0;j<128;j++)ddc_byte(i,j,edid[j]);
    }
    hdmi_service();
    for(unsigned j=0;j<6;j++){
        if(j==4)phygrf[1][32]=4;
        if(j==5)phygrf[1][32]=14;
        now=vop.due;hdmi_service();
    }
    assert(cru[0x8d0/4]==0x2000&&!cru[0x8d4/4]);
    assert(vop.armed==2&&hdptx_hz(1)==74250000&&cru[0x920/4]==0x120);
    assert(cru[0x8f0/4]==0x800&&cru[0x8f4/4]==1);
    assert(tx[1][0x44/4]==0x400&&tx[1][0x968/4]==16);
    display_regs[0]=0;display_regs[0xb8/4]=32;
    assert(hdmi_irq(188));hdmi_service();
    assert(arm_ports[1].mode.width==1280&&!vop.due);
    hdmi_level(0);
    for(unsigned j=0;j<128;j++)ddc_byte(0,j,edid[j]);
    hdmi_service();
    for(unsigned j=0;j<6;j++){
        if(j==4)phygrf[0][32]=4;
        if(j==5)phygrf[0][32]=14;
        now=vop.due;hdmi_service();
    }
    assert(!cru[0x8d0/4]&&!cru[0x8d4/4]);
    assert(vop.armed==1&&hdptx_hz(0)==148500000);
    display_regs[0]=0;display_regs[0xa8/4]=32;
    assert(hdmi_irq(188));hdmi_service();
    assert(arm_ports[0].mode.width==1920&&!vop.due);
    assert(hdptx_rate(297000));
    hdptx_pll(hdptx[0],297000);
    assert(hdptx_hz(0)==297000000);
    for(unsigned i=0;i<2;i++){
        ddc[i].video=ddc[i].gate60=ddc[i].gate61=0;
        tx[i][0x44/4]=tx[i][0x968/4]=0;
    }
    memset(cru,0,sizeof cru);memset(pmuclk,0,sizeof pmuclk);
    hz=1000;now=saved;
    puts("PASS HDPTX two cold links, cancellation at six deadlines, lock faults and isolated retry");
}
// Firmware left two independent TMDS clocks running but no active pixels.
static void check_wake(void){
    assert(hdptx[0]&&hdptx[1]&&vop.irq==188);
    memset(cru,0,sizeof cru);memset(pmuclk,0,sizeof pmuclk);
    pmu[0x290/4]=0x50000;
    grf[0x384/4]=0x1010000;
    vop_mode(0,0,0,0,0,0);
    display_regs[0x28/4]=0x40028;
    display_regs[0x2c/4]=0x660000;
    display_regs[0x604/4]=0x32;
    display_regs[0x608/4]=0x4007810;
    cru[0x4c0/4]=0x480;
    for(unsigned i=0;i<2;i++){
        display_regs[(0xc00+256*i)/4]=1u<<31;
        display_regs[(0x1810+512*i)/4]=0;
        uint32_t *phy=txphy[i];
        phygrf[i][0]=0xe0;phygrf[i][32]=14;
        phy[0x59]=0x11;phy[0x51]=i?124:123;
        phy[0x5e]=64;phy[0x60]=i?62:4;phy[0x64]=i?8:0;
        phy[0x65]=i?16:3;phy[0x69]=5;phy[0x6c]=i?0:5;phy[0x70]=i?1:16;
        phy[0x86]=i?0x71:0x31;
        assert(hdptx_hz(i)==(i?74250000:148500000));
    }
    Display d={0};
    board_video(&d,dma_pages);
    assert(!d.pixels&&!video_writes);
    GpuTimings modes;char name[32];unsigned rate=0;
    assert(edid_parse(&modes,edid,128,0,0,name,&rate)&&modes.count==2);
    arm_ports[0].present=1;arm_ports[0].sink=123;
    uint64_t free=available;
    struct {uint32_t *reg,mask;} block[]={
        {phygrf[0]+32,2},{phygrf[0],1},{txphy[0]+0x60,4},{txphy[0]+0x51,2},
        {txphy[0]+0x86,2},{cru+0x920/4,32},{cru+0x4c0/4,128},{cru+0xad0/4,0x4000},
        {display_regs+0x604/4,2},{display_regs+0x608/4,1},{display_regs+0x1810/4,1},
        {display_regs+0xa0/4,2},{display_regs+0x80/4,1},{tx[0]+0x968/4,1},{tx[0]+0xaa8/4,8192}
    };
    for(unsigned j=0;j<sizeof block/sizeof *block;j++){
        *block[j].reg^=block[j].mask;
        vop_offer(0,&modes);
        assert(available==free&&!vop.work&&!video_writes);
        *block[j].reg^=block[j].mask;
    }
    // Cable removal during the bounded clear must cancel without MMIO.
    vop_offer(0,&modes);hdmi_service();
    assert(vop.work==1&&!video_writes);
    arm_ports[0].sink=0;hdmi_service();
    assert(!vop.work&&!vop.start[0].sink&&!video_writes);
    for(unsigned i=0;i<2;i++){
        hdmi_level(i);
        for(unsigned j=0;j<128;j++)ddc_byte(i,j,edid[j]);
    }
    hdmi_service();
    assert(!video_writes&&vop.work==3&&hdmi_pending()&&available<free);
    for(unsigned n=0;n<128&&vop.work;n++)hdmi_service();
    assert(!vop.work&&vop.armed==3&&hdmi_deadline(now+hz)==now+hz/4);
    assert(!arm_ports[0].mode.pixels&&!arm_ports[1].mode.pixels&&!hdmi_irq(188));
    assert(display_regs[0xc48/4]==(2200u<<16|44)&&display_regs[0xc4c/4]==(192u<<16|2112));
    assert(display_regs[0xc50/4]==(1125u<<16|5)&&display_regs[0xc54/4]==(41u<<16|1121));
    assert(display_regs[0xd48/4]==(1650u<<16|40)&&display_regs[0xd4c/4]==(260u<<16|1540));
    assert(display_regs[0x181c/4]==1920&&display_regs[0x1a1c/4]==1280);
    assert(display_regs[0xc00/4]==15&&display_regs[0xd00/4]==15);
    assert(display_regs[0x1804/4]==160&&display_regs[0x1a04/4]==192);
    assert(display_regs[0xa0/4]==32&&display_regs[0xb0/4]==32);
    display_regs[0xa8/4]=1;
    assert(!hdmi_irq(188)&&vop.armed==3);
    display_regs[0]=0;
    display_regs[0xa8/4]=32;
    assert(hdmi_irq(188)&&!hdmi_irq(188));hdmi_service();
    assert(arm_ports[0].mode.width==1920&&!arm_ports[1].mode.pixels&&vop.armed==2);
    uint64_t held=available;
    now=vop.due;hdmi_service();
    assert(!vop.armed&&!vop.due&&!arm_ports[1].mode.pixels&&available==held);
    assert(!hdmi_irq(188)&&display_regs[0xd00/4]==(1u<<31));
    // Redetect after a lost IRQ. Reuse the pinned buffer. A delayed frame
    // with a different link clock must not publish the old resolution.
    route_fail=1;vop_offer(1,&modes);hdmi_service();route_fail=0;
    assert(!vop.armed&&!vop.work&&!vop.due&&available==held);
    vop_offer(1,&modes);hdmi_service();
    assert(vop.armed==2&&available==held);
    display_regs[0]=0;display_regs[0xb8/4]=32;
    txphy[1][0x86]^=16;
    assert(hdmi_irq(188));hdmi_service();
    assert(!arm_ports[1].mode.pixels&&!vop.armed&&available==held);
    txphy[1][0x86]^=16;
    vop_offer(1,&modes);hdmi_service();
    display_regs[0]=0;display_regs[0xb8/4]=32;
    assert(hdmi_irq(188));hdmi_service();
    assert(arm_ports[1].mode.width==1280&&available==held&&!vop.armed&&!vop.due);
    video_writes=0;
    for(unsigned i=0;i<2;i++){
        arm_ports[i].mode=(Display){0};
        display_regs[(0xc00+256*i)/4]=1u<<31;
    }
    check_phy();
    assert(pages_put((uintptr_t)vop.start[0].fb.pixels)&&pages_put((uintptr_t)vop.start[1].fb.pixels));
    memset(vop.start,0,sizeof vop.start);vop.allocate=NULL;
    memset(arm_ports,0,sizeof arm_ports);pmu[0x290/4]=0;
    puts("PASS dual HDMI standby, EDID clocks, queued clears, first frame and lost IRQ fencing");
}
