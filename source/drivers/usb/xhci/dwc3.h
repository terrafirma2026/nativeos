// Firmware supplies a powered host with PHY and clocks initialized.
// Keep global DWC3 registers outside the xHCI capability walker.
Device hosts[USB_PORTS];
unsigned host_count,host_first;
static volatile uint32_t *usb_iman[USB_PORTS];
extern void arm_xirq(void);
int board_usb_irq(unsigned i,volatile uint32_t *iman){
    if(i>=host_count)return 0;
    unsigned id=arm_device[host_first+i].irq;
    if(iman)usb_iman[i]=iman;
    if(!gic_route(id,iman!=NULL))return 0;
    if(!iman)usb_iman[i]=NULL;
    return 1;
}
static int host_ready(uintptr_t base){
#ifdef ARM_VIRT_TEST
    // Generic xHCI has no DesignWare global registers.
    return base==0x10000000;
#else
    unsigned ip=read32(base+0xc120)>>16;
    if(ip!=0x5533&&ip!=0x3331&&ip!=0x3332)return 0;
    unsigned control=read32(base+0xc110);
    return (control&0x3800)==0x1000; // host role, core reset released
#endif
}
static void usb_hosts(const void *dt){
    host_first=arm_count;
    int n=-1;
    while(host_count<USB_PORTS&&arm_count<ARM_DEVICES&&
          (n=fdt_node_offset_by_compatible(dt,n,"rockchip,rk3588-dwc3"))>=0){
        if(!enabled_node(dt,n)||!match(dt,n,"dr_mode","host"))continue;
        uint64_t size=0;
        uintptr_t base=reg_range(dt,n,0,&size);
        unsigned irq=spi(dt,n);
        if(!base||base>UINT32_MAX-0xc124||(base&4095)||!irq||irq==hw.irq||size<0xc124)continue;
        if(!host_ready(base))continue;
        device("DWC3 host",base,0x0c0330,irq,NULL);
        if(host_count)hosts[host_count-1].next_class=1;
        hosts[host_count]=(Device){.key=host_count,.class_rev=0x0c033000,
            .bar={base},.length={0xc100}};
        host_count++;
    }
}
