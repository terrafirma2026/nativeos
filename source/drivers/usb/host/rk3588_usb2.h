// RK3588 pairs each OHCI host with one EHCI sharing its clock and PHY.
// Never take a port away from a running high-speed schedule.
typedef struct {int node;unsigned slot;} RkUsbPort;
static int rk_usb2_ready(const void *dt,unsigned i,RkUsbPort high,RkUsbPort full){
    int node=full.node,eh=high.node;
    uintptr_t base=arm_device[full.slot].base;
    if(arm_device[full.slot].irq!=248+3*i||!rk_window(dt,node,0,base,0x90)||
       !rk_ready(dt,node,RK_USB)||fdt_getprop(dt,node,"iommus",NULL))return 0;
    uintptr_t cap=rk_window(dt,eh,0,base-0x40000,0x100);
    const fdt32_t *clk=dt_cells(dt,node,"clocks",7),*phy=dt_cells(dt,node,"phys",1);
    const fdt32_t *pair=dt_cells(dt,eh,"phys",1),*bus=dt_cells(dt,eh,"clocks",7);
    if(!cap||!rk_domain(dt,eh,RK_USB)||!clk||!phy||!pair||*pair!=*phy||!bus||memcmp(bus,clk,28)||
       !rk_clock_source(clk[0])||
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
    unsigned line=arm_device[high.slot].irq;
    int idle=!(read32(op)&0x33)&&(read32(op+4)&0xf000)==0x1000;
    if(idle&&ehci_count<USB2_BUSES&&line==247+3*i&&!fdt_getprop(dt,eh,"iommus",NULL)){
        ehci_bus[ehci_count++]=(Usb2Bus){cap,high.slot,line};
        return 1;
    }
    if(!(read32(op+0x40)&1)||(read32(op+0x44)&0x2000))return 1;
    if(!idle)return 0;
    write32(op+0x40,0);
    return !(read32(op+0x40)&1);
}
// Inventory both halves even if a companion is absent or inaccessible.
// Index by the physical port so firmware node order cannot change pairing.
static void usb2_discover(const void *dt){
    RkUsbPort pair[2][2]={0};
    for(unsigned full=0;full<2;full++){
        const char *compat=full?"rockchip,rk3588-ohci":"rockchip,rk3588-ehci";
        uintptr_t first=full?0xfc840000:0xfc800000;
        int n=-1;
        while(arm_count<ARM_DEVICES&&(n=fdt_node_offset_by_compatible(dt,n,compat))>=0){
            if(!enabled_node(dt,n))continue;
            uintptr_t b=reg_address(dt,n,0);
            if(!b)continue;
            unsigned slot=arm_count;
            device(full?"USB OHCI":"USB EHCI",b,full?0x0c0310:0x0c0320,spi(dt,n),NULL);
            if(b!=first&&b!=first+0x80000)continue;
            RkUsbPort *p=&pair[b!=first][full];
            *p=(RkUsbPort){p->node?-1:n,slot};
        }
    }
    for(unsigned i=0;i<2&&ohci_count<USB2_BUSES;i++){
        RkUsbPort eh=pair[i][0],oh=pair[i][1];
        if(eh.node<=0||oh.node<=0||!rk_usb2_ready(dt,i,eh,oh))continue;
        ohci_bus[ohci_count++]=(Usb2Bus){arm_device[oh.slot].base,oh.slot,arm_device[oh.slot].irq};
    }
}
