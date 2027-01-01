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
    if(mmu<0||fdt_node_check_compatible(dt,mmu,"rockchip,rk3588-iommu"))return;
    vop.mmu[0]=rk_window(dt,mmu,0,0xfdd97e00,8);
    vop.mmu[1]=rk_window(dt,mmu,1,0xfdd97f00,8);
    if(vop.mmu[0]&&vop.mmu[1])vop.base=base;
}
static int vop_ready(void){
    if(!vop.base||!rk_powered((1u<<16)|(1u<<18),0x16000)||!rk_clocks(52,0x305))return 0;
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
void board_video(Display *out,void *(*allocate)(uint32_t,unsigned)){
    if(out->pixels||!vop_ready())return;
    unsigned routes=read32(vop.base+0x28);
    for(unsigned i=0;i<2;i++){
        if(!hdmi[i].regs||!(routes&(8u<<(2*i))))continue;
        unsigned vp=(routes>>(16+2*i))&3,bit=1u<<vp;
        uintptr_t timing=vop.base+0xc00+vp*0x100;
        if((read32(timing)&0x800000a0)||(read32(vop.base)&bit))continue;
        unsigned w=vop_extent(read32(timing+0x4c)),h=vop_extent(read32(timing+0x54));
        unsigned pitch=(w+15)&~15u;
        if(w>4096||h>2160||!display_geometry(w,h,pitch,4096ULL*2160*4))continue;
        uintptr_t plane=vop_plane(vp,w,h);
        if(!plane)continue;
        unsigned bytes=pitch*h*4;
        uint32_t *pixels=allocate(vop.index,(bytes+4095)>>12);
        if(!pixels)return;
        memset(pixels,0,bytes);
        dma_release();
        // Program XRGB8888, stride in words and address in one frame update.
        write32(plane+0x10,read32(plane+0x10)&~0x1503eu);
        write32(plane+0x1c,pitch);
        write32(plane+0x14,(uint32_t)(uintptr_t)pixels);
        dma_release();
        write32(vop.base,0x8000|bit|(bit<<16));
        *out=(Display){pixels,w,h,pitch,0};
        arm_device[vop.index].driver="VOP2";
        return;
    }
}
