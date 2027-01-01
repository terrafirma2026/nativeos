// Firmware supplies a powered host with PHY and clocks initialized.
// Keep global DWC3 registers outside the xHCI capability walker.
Device hosts[USB_PORTS];
unsigned host_count,host_first;
#include "arm_irq.h"
int board_usb_irq(unsigned i,volatile uint32_t *iman){
    return i<host_count&&usb_route_irq(i,arm_device[host_first+i].irq,iman);
}
#ifndef ARM_VIRT_TEST
#include "rk3588.h"
static int host_ready(const void *dt,int n,uintptr_t base,unsigned irq){
    if(!rk_usb_ready(dt,n,base,irq))return 0;
    unsigned ip=read32(base+0xc120)>>16;
    if(ip!=0x5533&&ip!=0x3331&&ip!=0x3332)return 0;
    unsigned mode=read32(base+0xc140)&3;
    return (mode==1||mode==2)&&(read32(base+0xc110)&0x3800)==0x1000&&
           !(read32(base+0xc200)>>31)&&!(read32(base+0xc2c0)>>31);
}
#endif
static void usb_hosts(const void *dt){
    // Keep the active controllers contiguous for the shared host engine.
    struct Port {uintptr_t base;unsigned irq;} idle[USB_PORTS];
    unsigned skipped=0;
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
        if(size<0xc2c4||!irq||irq==hw.uart_irq||fdt_getprop(dt,n,"iommus",NULL)||
           !host_ready(dt,n,base,irq)){
            idle[skipped++]=(struct Port){base,irq};
            continue;
        }
        device("DWC3 host",base,0x0c0330,irq,NULL);
        if(host_count)hosts[host_count-1].next_class=1;
        hosts[host_count]=(Device){.key=host_count,.class_rev=0x0c033000,
            .bar={base},.length={0xc100}};
        host_count++;
    }
    for(unsigned i=0;i<skipped&&arm_count<ARM_DEVICES;i++)
        device("DWC3",idle[i].base,0x0c0330,idle[i].irq,NULL);
}
