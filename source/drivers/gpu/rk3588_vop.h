// Take over the primary linear eSmart plane on a running HDMI pipeline.
// Preserve clocks, link training, timing, blend and connector routing.
#include "core/dma.h"
static struct {
    uintptr_t base,mmu[2];
    unsigned index;
} vop;
static void vop_discover(const void *dt){
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-vop");
    uintptr_t base=rk_window(dt,n,0,0xfdd90000,0x2000);
    if(!base||arm_count==ARM_DEVICES)return;
    vop.index=arm_count;
    device("VOP2 display controller",base,0x038000,spi(dt,n),NULL);
    int mmu=fdt_node_offset_by_phandle(dt,prop(dt,n,"iommus"));
    if(!rk_domain(dt,n,RK_VOP)||mmu<0||fdt_node_check_compatible(dt,mmu,"rockchip,rk3588-iommu"))return;
    vop.mmu[0]=rk_window(dt,mmu,0,0xfdd97e00,8);
    vop.mmu[1]=rk_window(dt,mmu,1,0xfdd97f00,8);
    if(vop.mmu[0]&&vop.mmu[1])vop.base=base;
}
static int vop_ready(void){
    if(!vop.base||!rk_powered(RK_VOP)||!rk_powered(RK_VO1)||!rk_clocks(52,0x305))return 0;
    if(read32(vop.base+4)!=0x40176786||(read32(vop.base+0x34)&0x80))return 0;
    // Both bus masters must be in direct mode. Never disable translation.
    return !((read32(vop.mmu[0]+4)|read32(vop.mmu[1]+4))&3);
}
static unsigned vop_extent(uint32_t interval){
    unsigned start=interval>>16,end=interval&65535;
    return end>start?end-start:0;
}
static uintptr_t vop_plane(unsigned vp,unsigned w,unsigned h){
    unsigned route=read32(vop.base+0x608),layers=read32(vop.base+0x604);
    unsigned dims=((h-1)<<16)|(w-1);
    for(unsigned i=0;i<4;i++){
        if(((route>>(24+i*2))&3)!=vp)continue;
        unsigned id=2+(i&1)+((i&2)<<1),layer=0;
        while(layer<8&&((layers>>(4*layer))&15)!=id)layer++;
        if(layer==8)continue;
        uintptr_t plane=vop.base+0x1800+0x200*i;
        // Keep only full-screen, unscaled, unmirrored RGB planes.
        unsigned ctrl=read32(plane+0x10);
        if(!(ctrl&1)||((ctrl>>1)&31)>2||(read32(plane)&1)||(read32(plane+4)>>31))continue;
        if(read32(plane+0x20)!=dims||read32(plane+0x24)!=dims||read32(plane+0x28))continue;
        if((read32(plane+0x40)|read32(plane+0x70)|read32(plane+0xa0))&1)continue;
        return plane;
    }
    return 0;
}
Display arm_extra;
// Group HDMI routes by video port before touching a plane. Clones must
// share one allocation and exactly one configuration update.
void board_video(Display *out,void *(*allocate)(uint32_t,unsigned)){
    if(!vop_ready())return;
    unsigned routes=read32(vop.base+0x28),ports[4]={0};
    for(unsigned i=0;i<2;i++)
        if(hdmi[i].regs&&(routes&(8u<<(2*i))))ports[(routes>>(16+2*i))&3]|=1u<<i;
    Display boot=*out;
    // Keep at least 4 MiB of the board DMA pool for non-display devices.
    unsigned budget=34u<<20;
    for(unsigned vp=0;vp<4;vp++){
        if(!ports[vp])continue;
        unsigned bit=1u<<vp;
        uintptr_t timing=vop.base+0xc00+vp*0x100;
        if((read32(timing)&0x800000a0)||(read32(vop.base)&bit))continue;
        unsigned w=vop_extent(read32(timing+0x4c)),h=vop_extent(read32(timing+0x54));
        unsigned pitch=(w+15)&~15u;
        if(w>4096||h>2160||!display_geometry(w,h,pitch,4096ULL*2160*4))continue;
        uintptr_t plane=vop_plane(vp,w,h);
        if(!plane)continue;
        unsigned ctrl=read32(plane+0x10);
        Display mode=boot;
        if(boot.pixels){
            // Match SimpleFB only with evidence of the actual scanout.
            // Geometry alone cannot distinguish two identical monitors.
            uintptr_t address=read32(plane+0x14);
            if((uintptr_t)boot.pixels!=address)mode=arm_extra;
            if(!mode.pixels||(uintptr_t)mode.pixels!=address||w!=mode.width||h!=mode.height||
               (read32(plane+0x1c)&65535)!=mode.pitch||(ctrl&0x1103e)||
               !!(ctrl&0x4000)!=mode.red_first)continue;
        }else{
            unsigned bytes=pitch*h*4,pages=(bytes+4095)>>12;
            if(pages>budget/4096)continue;
            uint32_t *pixels=allocate(vop.index,pages);
            if(!pixels)continue;
            budget-=pages*4096;
            memset(pixels,0,bytes);
            dma_release();
            write32(plane+0x10,ctrl&~0x1503eu);
            write32(plane+0x1c,pitch);
            write32(plane+0x14,(uint32_t)(uintptr_t)pixels);
            dma_release();
            write32(vop.base,0x8000|bit|(bit<<16));
            mode=(Display){pixels,w,h,pitch,0};
            if(!out->pixels)*out=mode;
            arm_device[vop.index].driver="VOP2";
        }
        for(unsigned i=0;i<2;i++)if(ports[vp]&(1u<<i))arm_ports[i].mode=mode;
    }
}
