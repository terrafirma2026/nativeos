// RK3588 RGA2E, revision 3.2.63318. This engine has a private command
// processor and one interrupt. The Mali GPU and VOP2 remain independent.
#include "core/dma.h"
enum {
    RGA_DONE=4, RGA_ERRORS=3|(1<<17)|(1<<22)|(1<<25),
    RGA_ENABLE=0x700|(1<<18)|(1<<23)|(1<<26),
    RGA_CLEAR=0xf0|(1<<19)|(1<<24)|(1<<27)
};
static struct {
    uintptr_t base;
    Display firmware[BOARD_OUTPUTS];
    unsigned irq,slot,gates;
    volatile unsigned count;
    volatile int result;
    int routed;
} rga;
static void rga_firmware(const void *dt,unsigned slot,const Display *fb){
    uintptr_t addr=(uintptr_t)fb->pixels;
    uint64_t bytes=(uint64_t)fb->height*fb->pitch*4;
    if(dma_range32(fb->pixels,bytes)&&tree_ram_span(dt,addr,addr+bytes))rga.firmware[slot]=*fb;
}
static void rga_discover(const void *dt,const Display *first,const Display *second){
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-rga");
    uintptr_t b=rk_window(dt,n,0,0xfdb80000,0x180);
    if(!b||arm_count>=ARM_DEVICES)return;
    rga.slot=arm_count;
    unsigned irq=spi(dt,n);
    device("RGA2 raster accelerator",b,0x038000,irq,NULL);
    const fdt32_t *clock=rk_cells(dt,n,"clocks",6);
    const fdt32_t *reset=rk_cells(dt,n,"resets",6);
    const fdt32_t *power=rk_cells(dt,n,"power-domains",2);
    if(irq!=148||!rk.cru||!clock||!reset||!power||fdt32_to_cpu(power[1])!=21||
       fdt_getprop(dt,n,"iommus",NULL))return;
    int cru=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(clock[0]));
    if(!rk_window(dt,cru,0,rk.cru,0x1000))return;
    static const unsigned clocks[]={424,423,425};
    for(unsigned i=0;i<3;i++)
        if(clock[2*i]!=clock[0]||reset[2*i]!=clock[0]||
           fdt32_to_cpu(clock[2*i+1])!=clocks[i]||fdt32_to_cpu(reset[2*i+1])!=370-i)return;
    rga.base=b;
    rga.irq=irq;
    rga_firmware(dt,0,first);
    rga_firmware(dt,1,second);
}
int rga_target(const Display *d){
    uint64_t bytes=(uint64_t)d->pitch*d->height*4;
    if(!rga.base||!dma_range32(d->pixels,bytes)||((uintptr_t)d->pixels&3)||
       !display_geometry(d->width,d->height,d->pitch,bytes)||d->pitch>8192)return 0;
    if(arm_dma_window(d->pixels,bytes))return 1;
    for(unsigned i=0;i<BOARD_OUTPUTS;i++)if(display_same(d,rga.firmware+i))return 1;
    return 0;
}
int rga_idle(void){
    return !(read32(rga.base)&0x59)&&!(read32(rga.base+12)&1);
}
void rga_close(void){
    if(rga.routed){
        write32(rga.base+16,RGA_CLEAR);
        gic_route(rga.irq,0);
        rga.routed=0;
        rga.result=0;
        arm_device[rga.slot].driver=NULL;
    }
    if(rga.gates)rk_bits(rk.cru+0x8b4,rga.gates,rga.gates);
    rga.gates=0;
}
int rga_open(unsigned *key){
    if(!rga.base||rga.routed||
       !rk_powered(1u<<18,1u<<8)||!rk_clocks(44,5)||
       (read32(rk.cru+0xab0)&0x50)||(read32(rk.cru+0xab4)&0x380))return 0;
    // Do not disturb the video domain, shared roots or another owner's job.
    rga.gates=read32(rk.cru+0x8b4)&0x380;
    if(rga.gates)rk_bits(rk.cru+0x8b4,rga.gates,0);
    if(!rk_clocks(45,0x380)||read32(rga.base+0x28)!=0x03263318||!rga_idle()||
       (read32(rga.base+16)&(RGA_ENABLE|0x6800))||!gic_route(rga.irq,1)){
        rga_close();return 0;
    }
    rga.routed=1;
    *key=rga.slot;
    arm_device[rga.slot].driver="RGA2E";
    return 1;
}
void rga_reset(void){
    // This revision requires an explicit protected reset between batches.
    write32(rga.base+16,RGA_CLEAR);
    write32(rga.base+0x100,0);
    write32(rga.base,0x58);
    read32(rga.base);
    rga.count=0;
    rga.result=0;
}
int rga_submit(uint32_t address,unsigned count){
    if(!rga.routed||!rga_idle()||rga.count||!count||count>1024)return 0;
    rga.count=count;
    write32(rga.base+8,address);
    write32(rga.base,6); // command list, automatic clock gating, no auto-reset
    write32(rga.base+16,RGA_ENABLE|RGA_CLEAR);
    dma_release();
    write32(rga.base+4,(63u<<14)|((count-1)<<3)|1);
    return 1;
}
static int rga_irq(unsigned id){
    if(id!=rga.irq||!rga.routed)return 0;
    unsigned flags=read32(rga.base+16);
    if(!(flags&(RGA_ERRORS|RGA_DONE)))return 1;
    unsigned state=read32(rga.base+12),errors=read32(rga.base+0x1c);
    write32(rga.base+16,RGA_CLEAR);
    if(rga.count&&!rga.result){
        unsigned done=(state>>8)&4095;
        rga.result=!(flags&RGA_ERRORS)&&!(errors&3)&&!(state&1)&&
                   done==rga.count&&(state>>20)+1==done?1:-1;
    }
    return 1;
}
int rga_result(void){
    int result=rga.result;
    if(result){
        rga.count=0;
        rga.result=0;
    }
    return result;
}
