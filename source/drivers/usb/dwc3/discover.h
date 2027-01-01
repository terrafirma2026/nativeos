// Match the live role before handing each controller to a single engine.
enum { D3_HOST=1,D3_DEVICE=2 };
static struct {uintptr_t base,vbus;unsigned irq,slot,in,out;uint16_t vid,pid;uint8_t super;} d3_port;
Device hosts[USB_PORTS];
unsigned host_count,host_first;
#include "../xhci/arm_irq.h"
int board_usb_irq(unsigned i,volatile uint32_t *iman){
    return i<host_count&&usb_route_irq(i,arm_device[host_first+i].irq,iman);
}
#ifndef ARM_VIRT_TEST
#include "rk3588.h"
static unsigned dwc3_role(const void *dt,int n,uintptr_t base,unsigned irq,uint64_t size){
    unsigned roles=rk_usb_roles(dt,n,base,irq);
    if(!roles)return 0;
    unsigned ip=read32(base+0xc120)>>16;
    if(ip!=0x5533&&ip!=0x3331&&ip!=0x3332)return 0;
    unsigned mode=read32(base+0xc140)&3;
    unsigned role=read32(base+0xc110)&0x3800;
    if((read32(base+0xc200)>>31)||(read32(base+0xc2c0)>>31))return 0;
    if(role==0x1000&&(mode==1||mode==2))return roles&D3_HOST;
    if(!(roles&D3_DEVICE)||role!=0x2000||(mode!=0&&mode!=2)||size<0xca00)return 0;
    // A stopped, unclaimed peripheral with UTMI and both EP0 directions.
    unsigned p=read32(base+0xc14c),in=p>>18&31,total=p>>12&63;
    if(!(p&4)||!in||in>16||total<=in||total-in>16||
       (read32(base+0xc704)&0xc0000000)||!(read32(base+0xc70c)&(1u<<22))||
       (read32(base+0xc408)&65535)||read32(base+0xc40c)||read32(base+0xc720))return 0;
    d3_port.in=in;d3_port.out=total-in;
    // USB-C can operate with only the USB2 wires. Respect the firmware
    // speed ceiling and an unavailable PIPE without dropping that port.
    d3_port.super=((p&3)==1||(p&3)==2)&&!(read32(base+0xc2c0)&(1u<<17))&&
        (!fdt_getprop(dt,n,"maximum-speed",NULL)||match(dt,n,"maximum-speed","super-speed")||
         match(dt,n,"maximum-speed","super-speed-plus"));
    return D3_DEVICE;
}
#else
static unsigned dwc3_role(const void *dt,int n,uintptr_t base,unsigned irq,uint64_t size){
    return host_ready(dt,n,base,irq)?D3_HOST:0;
}
#endif
static inline int d3_session(void){
    return d3_port.vbus&&(read32(d3_port.vbus)&64);
}
static void dwc3_discover(const void *dt){
    // Keep the active controllers contiguous for the shared host engine.
    struct Port {uintptr_t base;unsigned irq;} idle[USB_PORTS];
    unsigned skipped=0;
    d3_port.base=d3_port.vbus=0;
    d3_port.slot=ARM_DEVICES;
    host_first=arm_count;
    int n=-1;
    while(host_count+skipped<USB_PORTS&&arm_count<ARM_DEVICES&&
          (n=fdt_node_offset_by_compatible(dt,n,"rockchip,rk3588-dwc3"))>=0){
        if(!enabled_node(dt,n))continue;
        uint64_t size=0;
        uintptr_t base=reg_range(dt,n,0,&size);
        unsigned irq=spi(dt,n);
        if(!base)continue;
        unsigned i=0;
        while(i<host_count&&hosts[i].bar[0]!=base&&arm_device[host_first+i].irq!=irq)i++;
        if(i<host_count)continue;
        i=0;
        while(i<skipped&&idle[i].base!=base&&(!irq||idle[i].irq!=irq))i++;
        if(i<skipped)continue;
        unsigned role=size<0xc2c4||!irq||irq==hw.uart_irq||fdt_getprop(dt,n,"iommus",NULL)?
            0:dwc3_role(dt,n,base,irq,size);
        if(role!=D3_HOST){
            if(role==D3_DEVICE){d3_port.base=base;d3_port.irq=irq;}
            idle[skipped++]=(struct Port){base,irq};
            continue;
        }
        device("DWC3 host",base,0x0c0330,irq,NULL);
        if(host_count)hosts[host_count-1].next_class=1;
        hosts[host_count]=(Device){.key=host_count,.class_rev=0x0c033000,
            .bar={base},.length={0xc100}};
        host_count++;
    }
    for(unsigned i=0;i<skipped&&arm_count<ARM_DEVICES;i++){
        int peripheral=idle[i].base==d3_port.base;
        if(peripheral)d3_port.slot=arm_count;
        device(peripheral?"DWC3 peripheral":"DWC3",idle[i].base,peripheral?0x0c03fe:0x0c0330,idle[i].irq,NULL);
    }
    if(d3_port.slot==ARM_DEVICES)d3_port.base=0;
    else tree_usb_identity(dt,fdt_path_offset(dt,"/chosen"),&d3_port.vid,&d3_port.pid);
}
