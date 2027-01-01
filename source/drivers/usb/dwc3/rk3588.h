// Firmware owns PHY setup, VBUS and USB-C role negotiation. Prove the
// controller bus is live before reading even the DesignWare ID register.
static unsigned rk_usb_phy(const void *dt,int n,unsigned port){
    const fdt32_t *p=dt_cells(dt,n,"phys",port==2?2:3);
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
        return rk_powered(RK_PHP)&&rk_clocks(32,128)&&rk_clocks(34,256)&&
               rk_clocks(35,0x780)&&rk_clocks(38,512)&&!(read32(rk.cru+0xa8c)&128)?D3_HOST:0;
    }
    int otg=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(p[0]));
    if(!enabled_node(dt,otg)||!rk_window(dt,phy,0,0xfed80000+port*0x10000,0x10000))return 0;
    int usb2=fdt_parent_offset(dt,otg);
    if(!enabled_node(dt,usb2)||fdt_node_check_compatible(dt,usb2,"rockchip,rk3588-usb2phy"))return 0;
    uintptr_t grf=rk_window(dt,fdt_parent_offset(dt,usb2),0,0xfd5d0000+port*0x4000,0xc4);
    if(!grf||!rk_ready(dt,n,RK_USB)||!rk_clocks(74,1)||!rk_clocks(1,2)||
       !rk_clocks(42,5|(0x70u<<(3*port)))||(read32(rk.cru+0xaa8)&(4|(16u<<(3*port))))||
       (read32(rk.cru+0xb20)&(256u<<port)))return 0;
    if((read32(grf)&1)||(read32(grf+12)&2048))return 0;
    // UTMI levels describe VBUS. Only GCTL selects the data role.
    if(port)return D3_HOST;
    unsigned v=read32(grf+0xc0),roles=v&128?D3_HOST:0;
    // An idle peripheral can wait for a cable only with an independent
    // BVALID route. Do not infer a role from the absence of VBUS.
    vbus.grf=grf;
    vbus.available=spi(dt,usb2)==VBUS_IRQ&&!fdt_node_check_compatible(dt,fdt_parent_offset(dt,usb2),
        "rockchip,rk3588-usb2phy-grf")&&!(read32(grf+0x10)&8)&&!read32(grf+0x80);
    if((v&64)||(vbus.available&&!(v&128)))roles|=D3_DEVICE;
    return roles;
}
static unsigned rk_usb_roles(const void *dt,int n,uintptr_t base,unsigned irq){
    unsigned port=base==0xfc000000?0:base==0xfc400000?1:base==0xfcd00000?2:3;
    if(port>=3||irq!=252+port)return 0;
    unsigned roles=match(dt,n,"dr_mode","host")?D3_HOST:
        port?0:match(dt,n,"dr_mode","otg")?D3_HOST|D3_DEVICE:
        match(dt,n,"dr_mode","peripheral")?D3_DEVICE:0;
    if(!roles)return 0;
    const fdt32_t *clk=dt_cells(dt,n,"clocks",port==2?10:6);
    const fdt32_t *reset=dt_cells(dt,n,"resets",2);
    if(!clk||!reset||reset[0]!=clk[0]||fdt32_to_cpu(reset[1])!=(port==2?308:338+port))return 0;
    if(!rk_clock_source(clk[0]))return 0;
    static const uint16_t ids[][5]={{404,403,402},{407,406,405},{362,361,360,363,370}};
    for(unsigned i=0;i<(port==2?5:3);i++)
        if(clk[2*i]!=clk[0]||fdt32_to_cpu(clk[2*i+1])!=ids[port][i])return 0;
    return roles&rk_usb_phy(dt,n,port);
}
