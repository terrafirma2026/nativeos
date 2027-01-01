// The board boots from the eMMC user area. Preserve the firmware pin mux
// and rails. Check both NVM domains before reading any host registers.
static unsigned rk_emmc_clock(uintptr_t base){
    // At reset the card uses a single data line. Select the fixed 24 MHz
    // source and bypass the high-speed DLL before enabling the card clock.
    uintptr_t clk=rk.cru+0x300+77*4;
    rk_bits(clk,0xff00,0x8000);
    if((read32(clk)&0xff00)!=0x8000)return 0;
    write32(base+0x800,(1u<<24)|1);
    write32(base+0x804,1u<<31);
    write32(base+0x808,0);
    write32(base+0x810,0);
    write32(base+0x80c,(1u<<27)|(1u<<26)|(16u<<16));
    write32(base+0x52c,read32(base+0x52c)|1);
    return 24;
}
static void rk_card(const void *dt,unsigned selected){
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-dwcmshc");
    uintptr_t base=rk_window(dt,n,0,0xfe2e0000,0x814);
    if(!base||spi(dt,n)!=237||prop(dt,n,"bus-width")!=8||
       !fdt_getprop(dt,n,"non-removable",NULL))return;
    if(!rk_powered(1u<<23,1u<<18)||(read32(rk.pmu+0x180)&(1u<<24))||
       !rk_clocks(31,0x1f7)||(read32(rk.cru+0xa00+31*4)&0x1f0)){
        device("eMMC",base,0x080500,237,NULL);
        return;
    }
    card_register((CardHost){.base=base,.irq=237,.kind=CARD_EMMC,.prepare=rk_emmc_clock},selected);
}

#include "core/dma.h"
#include "drivers/board/scmi_clock.h"
static void rk_sd(const void *dt,unsigned selected){
    int n=-1;
    while((n=fdt_node_offset_by_compatible(dt,n,"rockchip,rk3588-dw-mshc"))>=0){
        uintptr_t base=rk_window(dt,n,0,0xfe2c0000,0x98);
        if(!base)continue;
        unsigned irq=spi(dt,n);
        if(selected!=CARD_SDHC||irq!=235||prop(dt,n,"bus-width")!=4||
           prop(dt,n,"fifo-depth")!=256||fdt_getprop(dt,n,"iommus",NULL)||
           !rk_powered(1u<<26,0)||!rk_scmi_clocks(dt,n)){
            device("microSD",base,0x080500,irq,NULL);
            return;
        }
        card_register((CardHost){.base=base,.irq=irq,.kind=CARD_SDHC},selected);
        return;
    }
}
