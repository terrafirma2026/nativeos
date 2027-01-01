// Adopt running HDMI planes or start an idle plane on an independent route.
// Preserve active routes. Only assign the shared mixer on an idle controller.
#include "core/dma.h"
typedef struct {
    Display fb;
    GpuTiming mode;
    uintptr_t plane;
    uint64_t deadline,sink;
    Hdptx phy;
    unsigned cleared;
    uint8_t cold,frame,connect;
} VopStart;
static struct {
    uintptr_t base,mmu[2],grf;
    unsigned wired,owner,owned,wake; // DT mask, setup VP + 1, enabled HDMI bits, deferred clocks
    unsigned index,irq,budget;
    void *(*allocate)(uint32_t,unsigned);
    VopStart start[2];
    uint64_t due;
    volatile unsigned work,armed;
} vop;
// Match both ends of the display graph and the corresponding DCLK.
static int vop_wired(const void *dt,int n,unsigned i){
    int ports=fdt_subnode_offset(dt,n,"ports");
    int vp=fdt_subnode_offset(dt,ports,i?"port@1":"port@0");
    int out=fdt_subnode_offset(dt,vp,i?"endpoint@8":"endpoint@2");
    if(!enabled_node(dt,ports)||!enabled_node(dt,vp)||!enabled_node(dt,out)||!dt_cells(dt,vp,"reg",1)||
       prop(dt,vp,"reg")!=i||prop(dt,out,"reg")!=(i?8:2))return 0;
    int in=fdt_node_offset_by_phandle(dt,prop(dt,out,"remote-endpoint"));
    if(!enabled_node(dt,in)||!fdt_get_phandle(dt,out)||
       prop(dt,in,"remote-endpoint")!=fdt_get_phandle(dt,out))return 0;
    int sink=fdt_parent_offset(dt,in),group=fdt_parent_offset(dt,sink);
    int tx=fdt_parent_offset(dt,group);
    if(!enabled_node(dt,sink)||!enabled_node(dt,group)||!dt_cells(dt,sink,"reg",1)||prop(dt,sink,"reg")||
       !rk_window(dt,tx,0,0xfde80000+0x20000*i,0x3030)||
       fdt_node_check_compatible(dt,tx,"rockchip,rk3588-dw-hdmi-qp"))return 0;
    int count;
    const fdt32_t *clk=fdt_getprop(dt,n,"clocks",&count);
    return clk&&count>=56&&rk_clock_source(clk[0])&&clk[2]==clk[0]&&clk[12]==clk[0]&&
           fdt32_to_cpu(clk[1])==605&&fdt32_to_cpu(clk[3])==604&&fdt32_to_cpu(clk[13])==603&&
           fdt_stringlist_search(dt,n,"clock-names",i?"dclk_vp1":"dclk_vp0")==2+(int)i&&
           rk_clock_source(clk[4+2*i])&&fdt32_to_cpu(clk[5+2*i])==609+i;
}
static void vop_discover(const void *dt){
    vop.base=vop.grf=vop.wired=vop.owner=vop.owned=0;
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-vop");
    uintptr_t base=rk_window(dt,n,0,0xfdd90000,0x2000);
    if(!base||arm_count==ARM_DEVICES)return;
    vop.index=arm_count;
    vop.irq=spi(dt,n);
    device("VOP2 display controller",base,0x038000,vop.irq,NULL);
    int mmu=fdt_node_offset_by_phandle(dt,prop(dt,n,"iommus"));
    if(!rk_domain(dt,n,RK_VOP)||mmu<0||fdt_node_check_compatible(dt,mmu,"rockchip,rk3588-iommu"))return;
    vop.mmu[0]=rk_window(dt,mmu,0,0xfdd97e00,8);
    vop.mmu[1]=rk_window(dt,mmu,1,0xfdd97f00,8);
    if(!vop.mmu[0]||!vop.mmu[1])return;
    vop.base=base;
    int grf=fdt_node_offset_by_phandle(dt,prop(dt,n,"rockchip,vop-grf"));
    if(grf<0||fdt_node_check_compatible(dt,grf,"rockchip,rk3588-vop-grf"))return;
    vop.grf=rk_window(dt,grf,0,0xfd5a4000,12);
    if(vop.grf)for(unsigned i=0;i<2;i++)if(vop_wired(dt,n,i))vop.wired|=1u<<i;
}
static int vop_root(void){
    return vop.base&&rk_powered(RK_VOP)&&rk_powered(RK_VO1)&&rk_clocks(52,5)&&
           !(read32(rk.cru+0xad0)&0x370);
}
static int vop_direct(void){
    if(!rk_clocks(52,0x300)||read32(vop.base+4)!=0x40176786)return 0;
    // Both bus masters must be in direct mode. Never disable translation.
    return !((read32(vop.mmu[0]+4)|read32(vop.mmu[1]+4))&3);
}
static int vop_ready(void){
    return vop_root()&&vop_direct()&&!(read32(vop.base+0x34)&128);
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
static uint32_t *vop_buffer(unsigned pitch,unsigned h){
    unsigned pages=(pitch*h+1023)>>10;
    if(pages>vop.budget)return NULL;
    uint32_t *p=vop.allocate(vop.index,pages);
    if(p)vop.budget-=pages;
    return p;
}
static void vop_address(uintptr_t plane,const Display *d,unsigned ctrl){
    dma_release();
    write32(plane+0x1c,d->pitch);
    write32(plane+0x14,(uint32_t)(uintptr_t)d->pixels);
    write32(plane+0x10,(ctrl&~0x1503eu)|1);
}
static void vop_commit(unsigned bit){
    dma_release();
    write32(vop.base,0x8000|bit|(bit<<16));
}
Display arm_extra;
// Group HDMI routes by video port before touching a plane. Clones must
// share one allocation and exactly one configuration update.
void board_video(Display *out,void *(*allocate)(uint32_t,unsigned)){
    // An EDID arriving later may wake the controller. Never replace an
    // unmatched boot surface or access a stopped peripheral here.
    vop.budget=34u<<8;
    vop.allocate=out->pixels?NULL:allocate;
    vop.wake=0;
    if(!vop_ready()){
        if(!vop.wired)vop.allocate=NULL;
        vop.wake=vop.allocate!=NULL;
        return;
    }
    if(!out->pixels&&vop.wired&&!rk_clocks(52,8)&&!(read32(vop.base+0x28)&0x3ff))vop.wake=1;
    unsigned routes=read32(vop.base+0x28),ports[4]={0};
    for(unsigned i=0;i<2;i++)
        if(hdmi[i].regs&&(routes&(8u<<(2*i))))ports[(routes>>(16+2*i))&3]|=1u<<i;
    Display boot=*out;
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
            // A matched firmware surface leaves one independent slot free.
            if(!arm_extra.pixels&&!mode.red_first)vop.allocate=allocate;
        }else{
            uint32_t *pixels=vop_buffer(pitch,h);
            if(!pixels)continue;
            memset(pixels,0,pitch*h*4);
            mode=(Display){pixels,w,h,pitch,0};
            vop_address(plane,&mode,ctrl);
            vop_commit(bit);
            if(!out->pixels)*out=mode;
            arm_device[vop.index].driver="VOP2";
        }
        for(unsigned i=0;i<2;i++)if(ports[vp]&(1u<<i))arm_ports[i].mode=mode;
    }
}

#include "rk3588_scanout.h"
