#include "i2c_rk3x.h"

// I2C6 M0 shares GPIO0_C7 and GPIO0_D0 with the PMU. Both pins must
// already be routed, or both available as inputs with interrupts off.
static int i2c6_pins(const void *dt,int node,int cru){
    int group=fdt_node_offset_by_phandle(dt,prop(dt,node,"pinctrl-0"));
    const fdt32_t *pins=rk_cells(dt,group,"rockchip,pins",8);
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-ioc");
    uintptr_t io=rk_window(dt,n,0,0xfd5f0000,0x801c);
    if(!io||!pins)return 0;
    unsigned mask=0;
    for(unsigned i=0;i<=4;i+=4){
        unsigned pin=fdt32_to_cpu(pins[i+1]);
        int cfg=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(pins[i+3]));
        if(pins[i]||(pin!=23&&pin!=24)||fdt32_to_cpu(pins[i+2])!=9||
           cfg<0||!fdt_getprop(dt,cfg,"bias-disable",NULL)||
           !fdt_getprop(dt,cfg,"input-schmitt-enable",NULL))return 0;
        mask|=1u<<(pin-16);
    }
    if(mask!=0x180)return 0;
    unsigned c=read32(io+0x4008)>>12&15,d=read32(io+0x400c)&15;
    if(c==8&&d==8)return (read32(io+0x8014)>>12&15)==9&&(read32(io+0x8018)&15)==9;
    if(c||d)return 0;
    uintptr_t bank=rk_window(dt,fdt_path_offset(dt,"gpio0"),0,0xfd8a0000,0x18);
    if(!bank||!rk_window(dt,cru,0,rk.cru,0x30a18))return 0;
    uintptr_t pm=rk.cru+0x30000;
    if((read32(pm+0x800)&128)||(read32(pm+0x814)&0x21)||
       (read32(pm+0xa14)&0x60)||((read32(bank+12)|read32(bank+20))&mask))return 0;
    rk_bits(io+0x402c,0xc000,0);
    rk_bits(io+0x4030,3,0);
    rk_bits(io+0x4044,128,128);
    rk_bits(io+0x4048,1,1);
    rk_bits(io+0x8014,0xf000,0x9000);
    rk_bits(io+0x8018,15,9);
    rk_bits(io+0x4008,0xf000,0x8000);
    rk_bits(io+0x400c,15,8);
    return 1;
}
static unsigned i2c6_open(const void *dt,int node,uintptr_t base,unsigned irq){
    const fdt32_t *clks=rk_cells(dt,node,"clocks",4);
    if(irq!=355||!rk.cru||!clks||clks[0]!=clks[2]||fdt32_to_cpu(clks[1])!=136||
       fdt32_to_cpu(clks[3])!=128||prop(dt,node,"clock-frequency")<100000||
       !rk_clocks(1,2)||(read32(rk.cru+0xa28)&8192)||(read32(rk.cru+0xa2c)&32))return 0;
    int cru=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(clks[0]));
    if(!rk_window(dt,cru,0,rk.cru,0x1000))return 0;
    unsigned parent=(read32(rk.cru+0x320)>>7)&3;
    unsigned slow=read32(rk.cru+0x398)&(1u<<11);
    if(parent==3||!rk_clocks(0,(slow?2:8)|(2u>>parent)))return 0;
    unsigned pclk=read32(rk.cru+0x828)&8192,clk=read32(rk.cru+0x82c)&32;
    if(pclk)rk_bits(rk.cru+0x828,pclk,0);
    if(clk)rk_bits(rk.cru+0x82c,clk,0);
    if(rk_clocks(10,8192)&&rk_clocks(11,32)&&!(read32(base)&0x19)&&
       !read32(base+0x18)&&gic_route(irq,1)){
        if(i2c6_pins(dt,node,cru))return slow?100:200;
        gic_route(irq,0);
    }
    if(clk)rk_bits(rk.cru+0x82c,clk,clk);
    if(pclk)rk_bits(rk.cru+0x828,pclk,pclk);
    return 0;
}

// Inventory the controller even when no supported client is attached.
// Leave power, mux and interrupt routing untouched until the first client.
static int i2c6_discover(const void *dt,RkI2c *bus){
    int node=-1;
    while((node=fdt_node_offset_by_compatible(dt,node,"rockchip,rk3588-i2c"))>=0){
        uintptr_t base=rk_window(dt,node,0,0xfec80000,0x220);
        if(!base)continue;
        bus->base=base;
        bus->irq=spi(dt,node);
        device("I2C6",base,0x0c8000,bus->irq,NULL);
        return node;
    }
    return -1;
}
