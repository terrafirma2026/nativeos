#include <assert.h>
#include <stdio.h>
#include "tree.h"
#include "drivers/gpu/simplefb.h"

#include "board.h"
static RkBoard hw;
static unsigned arm_count,ip,role;
static struct {unsigned irq;} arm_device[ARM_DEVICES];
static void device(const char *name,uintptr_t base,unsigned cls,unsigned irq,const char *driver){
    assert(base==0xfc400000&&irq==253&&cls==0x0c0330);
    arm_device[arm_count++].irq=irq;
}
static int gic_route(unsigned id,int on){return id==253;}
static unsigned read32(uintptr_t addr){
    assert(addr==0xfc40c120||addr==0xfc40c110);
    return addr==0xfc40c120?ip:role;
}
#include "drivers/usb/xhci/dwc3.h"
static void check_hosts(const void *dt){
    role=0x1000;
    usb_hosts(dt);
    assert(!host_count);
    ip=0x33310000;
    for(role=0x1800;role<=0x3000;role+=0x800){
        usb_hosts(dt);
        assert(!host_count);
    }
    role=0x1000;
    usb_hosts(dt);
    assert(host_count==1&&hosts[0].bar[0]==0xfc400000);
    uint32_t iman=0;
    assert(board_usb_irq(0,&iman)&&usb_iman[0]==&iman);
    assert(board_usb_irq(0,NULL)&&!usb_iman[0]&&!board_usb_irq(1,NULL));
    puts("PASS DWC3 host selection, role, reset and interrupt binding");
}

int main(int argc,char **argv){
    static unsigned char dt[512*1024] __attribute__((aligned(8)));
    assert(argc==2);
    FILE *file=fopen(argv[1],"rb");
    assert(file);
    size_t bytes=fread(dt,1,sizeof dt,file);fclose(file);
    assert(bytes>=40&&bytes==fdt_totalsize(dt));
    assert(!fdt_open_into(dt,dt,sizeof dt));
    int ram=fdt_add_subnode(dt,0,"memory@0");
    assert(ram>=0&&!fdt_setprop_string(dt,ram,"device_type","memory"));
    fdt64_t r[]={0,cpu_to_fdt64(0xf0000000)};
    assert(!fdt_setprop(dt,ram,"reg",r,sizeof r));
    RkBoard b={0};
    r[0]=cpu_to_fdt64(0x40000000);
    assert(!fdt_setprop(dt,ram,"reg",r,sizeof r)&&!rk_discover(dt,&b));
    r[0]=0;
    assert(!fdt_setprop(dt,ram,"reg",r,sizeof r));
    assert(rk_discover(dt,&b));
    assert(b.gic==0xfe600000&&b.redist==0xfe680000&&b.redist_size>=8*0x20000);
    assert(b.uart==0xfeb50000&&b.irq==365&&b.psci==1&&b.cpus==254);
    check_hosts(dt);
    assert(!simplefb(dt).pixels);
    int chosen=fdt_path_offset(dt,"/chosen");
    int fb=fdt_add_subnode(dt,chosen,"framebuffer@8000000");
    assert(fb>=0&&!fdt_setprop_string(dt,fb,"compatible","simple-framebuffer"));
    assert(!fdt_setprop_string(dt,fb,"format","x8r8g8b8"));
    assert(!fdt_setprop_u32(dt,fb,"width",1280)&&!fdt_setprop_u32(dt,fb,"height",720));
    assert(!fdt_setprop_u32(dt,fb,"stride",5120));
    fdt64_t screen_range[]={cpu_to_fdt64(0x08000000),cpu_to_fdt64(5120*720)};
    assert(!fdt_setprop(dt,fb,"reg",screen_range,sizeof screen_range));
    assert(simplefb(dt).width==1280&&simplefb(dt).pitch==1280);
    screen_range[0]=cpu_to_fdt64(ARM_DMA_BASE);
    assert(!fdt_setprop(dt,fb,"reg",screen_range,sizeof screen_range)&&!simplefb(dt).pixels);
    assert(!fdt_setprop_string(dt,0,"compatible","rockchip,rk3588"));
    assert(!rk_discover(dt,&b));
    puts("PASS RK3588 board, GIC, UART, PSCI, eight CPU affinities and board mismatch");
}
