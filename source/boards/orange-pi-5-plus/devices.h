// Describe enabled hardware independently from driver attachment. An inventory
// entry never grants permission to read a clock-gated peripheral.
static void inventory(const void *dt){
    int gpu=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-mali");
    if(enabled_node(dt,gpu))device("Mali-G610",reg_address(dt,gpu,0),0x030200,named_spi(dt,gpu,"gpu"),NULL);
    static const struct {const char *compatible,*name;unsigned cls;} parts[]={
        {"rockchip,rk3588-vop","VOP2 display controller",0x038000},
        {"rockchip,rk3588-pcie","PCIe",0x060400},
        {"rockchip,rk3588-dw-mshc","SD card",0x080500},
        {"rockchip,rk3588-dwcmshc","eMMC",0x080500},
        {"rockchip,rk3588-tsadc","Thermal sensors",0x118000},
        {"rockchip,rk3588-ehci","USB EHCI",0x0c0320},
        {"rockchip,rk3588-ohci","USB OHCI",0x0c0310}
    };
    for(unsigned i=0;i<sizeof parts/sizeof *parts;i++){
        int n=-1;
        while((n=fdt_node_offset_by_compatible(dt,n,parts[i].compatible))>=0)
            if(enabled_node(dt,n))device(parts[i].name,reg_address(dt,n,0),parts[i].cls,spi(dt,n),NULL);
    }
}
