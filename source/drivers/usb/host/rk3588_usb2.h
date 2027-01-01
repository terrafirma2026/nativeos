#include "../rk3588.h"
// RK3588 pairs each OHCI host with one EHCI sharing its clock and PHY.
// Never take a port away from a running high-speed schedule.
static int rk_usb2_ready(const void *dt,int node,uintptr_t base,unsigned irq){
    unsigned i=base==0xfc840000?0:base==0xfc8c0000?1:2;
    if(i>1||irq!=248+3*i||!rk_window(dt,node,0,base,0x90)||
       !rk_usb_power(dt,node)||fdt_getprop(dt,node,"iommus",NULL))return 0;
    int eh=-1;
    do eh=fdt_node_offset_by_compatible(dt,eh,"rockchip,rk3588-ehci");
    while(eh>=0&&reg_address(dt,eh,0)!=base-0x40000);
    uintptr_t cap=rk_window(dt,eh,0,base-0x40000,0x100);
    const fdt32_t *clk=rk_cells(dt,node,"clocks",7),*phy=rk_cells(dt,node,"phys",1);
    const fdt32_t *pair=rk_cells(dt,eh,"phys",1),*bus=rk_cells(dt,eh,"clocks",7);
    if(!cap||!clk||!phy||!pair||*pair!=*phy||!bus||memcmp(bus,clk,28)||
       !rk.cru||!rk_window(dt,fdt_node_offset_by_phandle(dt,fdt32_to_cpu(clk[0])),0,rk.cru,4096)||
       clk[0]!=clk[2]||clk[0]!=clk[4]||fdt32_to_cpu(clk[1])!=398+2*i||
       fdt32_to_cpu(clk[3])!=399+2*i||fdt32_to_cpu(clk[5])!=704)return 0;
    int port=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(*phy));
    int usb2=port<0?-1:fdt_parent_offset(dt,port);
    if(!enabled_node(dt,port)||!enabled_node(dt,usb2)||fdt_get_phandle(dt,usb2)!=fdt32_to_cpu(clk[6]))return 0;
    uintptr_t grf=rk_window(dt,fdt_parent_offset(dt,usb2),0,0xfd5d8000+0x4000*i,0xc4);
    unsigned gates=0xc00u<<(2*i);
    if(!grf||!rk_clocks(1,2)||!rk_clocks(74,5)||!rk_clocks(42,15|gates)||
       (read32(rk.cru+0xaa8)&(12|gates|(i?0:0x8000)))||
       (read32(rk.cru+0xaac)&(i?5:2))||(read32(rk.cru+0xb20)&(1024u<<i))||
       (read32(grf)&1)||(read32(grf+8)&4))return 0;
    unsigned len=read32(cap)&255;
    if(len<0x10||len>0x80||(len&3)||(read32(cap+4)&15)!=1||
       (read32(base)&255)!=0x10||(read32(base+4)&0x100))return 0;
    uintptr_t op=cap+len;
    // Admit only an idle companion. Firmware can leave an active schedule
    // behind even when the port is currently routed to OHCI.
    unsigned line=spi(dt,eh);
    if(ehci_count<USB2_BUSES&&line==247+3*i&&enabled_node(dt,eh)&&
       rk_usb_power(dt,eh)&&!fdt_getprop(dt,eh,"iommus",NULL)&&
       !(read32(op)&0x33)&&(read32(op+4)&0xf000)==0x1000){
        for(unsigned j=0;j<arm_count;j++)if(arm_device[j].base==cap){
            ehci_bus[ehci_count++]=(Usb2Bus){cap,j,line};
            return 1;
        }
    }
    if(!(read32(op+0x40)&1)||(read32(op+0x44)&0x2000))return 1;
    if((read32(op)&3)||!(read32(op+4)&0x1000))return 0;
    write32(op+0x40,0);
    return !(read32(op+0x40)&1);
}
static void usb2_discover(const void *dt){
    int n=-1;
    while(arm_count<ARM_DEVICES&&(n=fdt_node_offset_by_compatible(dt,n,"rockchip,rk3588-ohci"))>=0){
        if(!enabled_node(dt,n))continue;
        uintptr_t b=reg_address(dt,n,0);
        unsigned irq=spi(dt,n);
        unsigned i=0;
        while(i<ohci_count&&ohci_bus[i].base!=b)i++;
        if(i!=ohci_count)continue;
        if(ohci_count<USB2_BUSES&&rk_usb2_ready(dt,n,b,irq))
            ohci_bus[ohci_count++]=(Usb2Bus){b,arm_count,irq};
        device("USB OHCI",b,0x0c0310,irq,NULL);
    }
}
