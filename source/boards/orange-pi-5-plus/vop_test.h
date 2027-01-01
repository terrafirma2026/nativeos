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
