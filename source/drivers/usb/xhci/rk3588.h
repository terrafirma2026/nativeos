// Firmware owns PHY setup, VBUS and USB-C role negotiation. Prove the
// controller bus is live before reading even the DesignWare ID register.
static int rk_usb_phy(const void *dt,int n,unsigned port){
    const fdt32_t *p=rk_cells(dt,n,"phys",port==2?2:3);
    unsigned pipe=port==2?0:1;
    if(!p||fdt32_to_cpu(p[pipe+1])!=4)return 0;
    int phy=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(p[pipe]));
    if(port==2){
        // PHY2 shares its lane with PCIe and SATA. Never retarget it.
        if(!rk_window(dt,phy,0,0xfee20000,0x100))return 0;
        int other=-1,depth=-1;
        while((other=fdt_next_node(dt,other,&depth))>=0&&depth>=0){
            int len;
            const fdt32_t *q=fdt_getprop(dt,other,"phys",&len);
            if(other==n||!q||len<4||q[0]!=p[0])continue;
            int owner=other;
            while(owner>0&&enabled_node(dt,owner))owner=fdt_parent_offset(dt,owner);
            if(!owner)return 0;
        }
        return rk_powered(1u<<20,1u<<21)&&rk_clocks(32,128)&&rk_clocks(34,256)&&
               rk_clocks(35,0x780)&&rk_clocks(38,512)&&!(read32(rk.cru+0xa8c)&128);
    }
    int otg=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(p[0]));
    if(!enabled_node(dt,otg)||!rk_window(dt,phy,0,0xfed80000+port*0x10000,0x10000))return 0;
    int usb2=fdt_parent_offset(dt,otg);
    if(!enabled_node(dt,usb2)||fdt_node_check_compatible(dt,usb2,"rockchip,rk3588-usb2phy"))return 0;
    uintptr_t grf=rk_window(dt,fdt_parent_offset(dt,usb2),0,0xfd5d0000+port*0x4000,0xc4);
    const fdt32_t *pd=rk_cells(dt,n,"power-domains",2);
    if(!pd||fdt32_to_cpu(pd[1])!=31||!grf)return 0;
    int power=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(pd[0]));
    if(!rk.pmu||!enabled_node(dt,power)||!rk_window(dt,fdt_parent_offset(dt,power),0,rk.pmu,0x294)||
       !rk_powered(1u<<25,1u<<20)||!rk_clocks(74,1)||!rk_clocks(1,2)||
       !rk_clocks(42,5|(0x70u<<(3*port)))||(read32(rk.cru+0xaa8)&(4|(16u<<(3*port))))||
       (read32(rk.cru+0xb20)&(256u<<port)))return 0;
    // UTMI A-valid is required when adopting the connector on USB-C.
    return !(read32(grf)&1)&&!(read32(grf+12)&2048)&&(port||(read32(grf+0xc0)&128));
}
static int rk_usb_ready(const void *dt,int n,uintptr_t base,unsigned irq){
    unsigned port=base==0xfc000000?0:base==0xfc400000?1:base==0xfcd00000?2:3;
    if(port>=3||irq!=252+port||!rk.cru)return 0;
    if(!match(dt,n,"dr_mode","host")&&(port||!match(dt,n,"dr_mode","otg")))return 0;
    const fdt32_t *clk=rk_cells(dt,n,"clocks",port==2?10:6);
    const fdt32_t *reset=rk_cells(dt,n,"resets",2);
    if(!clk||!reset||reset[0]!=clk[0]||fdt32_to_cpu(reset[1])!=(port==2?308:338+port))return 0;
    int cru=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(clk[0]));
    if(!rk_window(dt,cru,0,rk.cru,0x1000))return 0;
    static const uint16_t ids[][5]={{404,403,402},{407,406,405},{362,361,360,363,370}};
    for(unsigned i=0;i<(port==2?5:3);i++)
        if(clk[2*i]!=clk[0]||fdt32_to_cpu(clk[2*i+1])!=ids[port][i])return 0;
    return rk_usb_phy(dt,n,port);
}
