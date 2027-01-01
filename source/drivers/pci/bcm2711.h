// Inspect the downstream port only after the PHY and data link are up.
// Bind a single idle xHCI endpoint only on the board's direct DMA window.
// Preserve existing bus numbers and skip any active controller.
PiHost pi_host;
static void pi_host_map(const void *dt,int node,uintptr_t rc,unsigned slot){
    uintptr_t cfg=rc+0x8000;
    unsigned pin=read32(cfg+0x3c)>>8&255;
    if(pi_host.cfg||!pin||pin>4)return;
    int len;
    const fdt32_t *p=fdt_getprop(dt,node,"interrupt-map",&len);
    unsigned irq=0;
    for(int i=0;p&&i+8<=len/4;i+=8)
        if(fdt32_to_cpu(p[i+3])==pin&&!p[i+5])irq=fdt32_to_cpu(p[i+6])+32;
    if(irq<32||irq>=1020)return;
    p=fdt_getprop(dt,node,"dma-ranges",&len);
    if(!p||len!=28||cells(p+1,2)||cells(p+3,2)||cells(p+5,2)<IO_END)return;
    p=fdt_getprop(dt,node,"ranges",&len);
    if(!p||len!=28||fdt32_to_cpu(p[0])!=0x2000000||cells(p+5,2)<(1u<<20))return;
    uint64_t bus=cells(p+1,2),cpu=cells(p+3,2);
    if(bus!=0xc0000000||cpu!=0x600000000ULL)return;
    unsigned bar=read32(cfg+16),cmd=read32(cfg+4)&65535;
    if((bar&3)||((bar&4)&&read32(cfg+20)))return;
    // Firmware may have assigned BAR0 for its keyboard. Only reclaim a
    // halted xHC in the known direct window, with decoding off for sizing.
    if((bar&~15u)&&(bar&~15u)!=bus)return;
    if(cmd&7){
        if(!(cmd&2)||(bar&~15u)!=bus||!(read32(rc+4)&2))return;
        unsigned cap=read32(cpu)&255;
        if(cap<32||(cap&3)||(read32(cpu+cap)&1)||!(read32(cpu+cap+4)&1))return;
        write32(cfg+4,cmd&~7u);
        if(read32(cfg+4)&7)return;
    }
    write32(cfg+16,~0u);
    unsigned bytes=-(read32(cfg+16)&~15u);
    write32(cfg+16,bar);
    if(bytes<4096||bytes>(1u<<20)||(bytes&(bytes-1))){write32(cfg+4,cmd);return;}
    write32(rc+0x20,(bus&0xfff00000)|(bus>>16));
    write32(rc+4,(read32(rc+4)&65535)|6);
    write32(cfg+16,bus);
    write32(cfg+4,(read32(cfg+4)&65535)|0x402);
    if((read32(cfg+16)&~15u)!=bus)return;
    ArmDevice *d=arm_device+slot;
    d->irq=irq;
    pi_host=(PiHost){cfg,cpu,irq,slot,
        {.key=d->base,.id=d->id,.class_rev=read32(cfg+8),.bar={bus},.length={bytes}}};
}
static void pi_pcie(const void *dt,int node,uintptr_t rc){
    if(!rc)return;
    device("PCI Express",rc,0x060000,0,"BCM2711");
    if(read32(rc)!=0x271114e4||(read32(rc+0x4068)&0x30)!=0x30)return;
    unsigned buses=read32(rc+0x18),bus=(buses>>8)&255;
    if(!(buses&0xffffff)){
        write32(rc+0x18,(buses&0xff000000)|0x10100);
        buses=read32(rc+0x18);bus=(buses>>8)&255;
    }
    if(!bus||bus>((buses>>16)&255))return;
    unsigned first=arm_count,count=1;
    for(unsigned fn=0;fn<count&&arm_count<ARM_DEVICES;fn++){
        write32(rc+0x9000,(bus<<20)|(fn<<12));
        unsigned id=read32(rc+0x8000);
        if(!(id&65535)||(id&65535)==65535)continue;
        if(!fn&&(read32(rc+0x800c)&0x800000))count=8;
        unsigned cls=read32(rc+0x8008)>>8;
        arm_device[arm_count++]=(ArmDevice){NULL,NULL,(bus<<8)|fn,cls,0,id,(bus<<8)|fn,first};
        if(cls==0x0c0330)arm_log("PCIe xHCI detected\n");
    }
    if(arm_count==first+1&&count==1&&arm_device[first].cls==0x0c0330)
        pi_host_map(dt,node,rc,first);
}
