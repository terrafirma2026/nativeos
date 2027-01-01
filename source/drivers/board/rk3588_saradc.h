// RK3588 TRM part 1, ch. 26. Hardware scans only the wired keys.
// High and low comparators alternate. No conversion-complete IRQ or CPU scan.
#include "rk3588_pins.h"
#include "drivers/input/adc_keys.h"
enum { SAR_IRQ=430, SAR_PCLK=0x4000, SAR_CLK=0x8000,
       SAR_HIGH=0x98, SAR_LOW=0x9c, SAR_HIT_H=0x114, SAR_HIT_L=0x118,
       SAR_AUTO=0x160, SAR_KEYS=2 };
static struct {
    uintptr_t base;
    uint64_t due;
    RkPinChange setup;
    AdcKey key[SAR_KEYS];
    unsigned slot,channels;
    volatile unsigned known,down;
} sar;
static int sar_wired(const void *dt,int n){
    const fdt32_t *clk=dt_cells(dt,n,"clocks",4),*rst=dt_cells(dt,n,"resets",2);
    int v=fdt_node_offset_by_phandle(dt,prop(dt,n,"vref-supply"));
    return spi(dt,n)==SAR_IRQ&&prop(dt,n,"#io-channel-cells")==1&&
        clk&&rk_clock_source(clk[0])&&clk[0]==clk[2]&&fdt32_to_cpu(clk[1])==145&&
        fdt32_to_cpu(clk[3])==144&&rst&&rst[0]==clk[0]&&fdt32_to_cpu(rst[1])==85&&
        enabled_node(dt,v)&&fdt_getprop(dt,v,"regulator-always-on",NULL)&&
        prop(dt,v,"regulator-min-microvolt")==1800000&&prop(dt,v,"regulator-max-microvolt")==1800000;
}
static void sar_attach(const void *dt){
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-saradc");
    uintptr_t b=rk_window(dt,n,0,0xfec10000,SAR_AUTO+4),c=rk.cru;
    if(!b||sar.base||arm_count==ARM_DEVICES)return;
    sar.slot=arm_count;
    device("Analog buttons",b,0x098000,spi(dt,n),NULL);
    if(!sar_wired(dt,n)||!rk_clocks(1,2)||(read32(c+0xa2c)&SAR_PCLK))return;
    unsigned channels=adc_keys(dt,n,sar.key,SAR_KEYS,1800000,4095);
    if(!channels)return;
    sar.setup.n=0;
    if(!rk_field(&sar.setup,c+0x82c,SAR_PCLK,0))goto fail;
    // A stopped single shot is reusable. Preserve an active, interrupt-
    // enabled or auto-scanning firmware controller.
    if((read32(b+0x10c)&3)!=2||(read32(b)&0xd0)||read32(b+SAR_AUTO)||
       read32(b+SAR_HIGH)||read32(b+SAR_LOW)||read32(b+0x100)||read32(b+0x104)||
       read32(b+0x110)||read32(b+SAR_HIT_H)||read32(b+SAR_HIT_L)||read32(b+0x11c))goto fail;
    // CLKSEL40 selects xin24m / 24. Reset once before starting the group.
    if(!rk_field(&sar.setup,c+0x82c,SAR_CLK,SAR_CLK)||
       !rk_field(&sar.setup,c+0x3a0,0x7fc0,0x4000|(23<<6))||
       !rk_field(&sar.setup,c+0x82c,SAR_CLK,0)||!gic_route(SAR_IRQ,1))goto fail;
    if(!rk_field(&sar.setup,c+0xa2c,SAR_PCLK,SAR_PCLK)){gic_route(SAR_IRQ,0);goto fail;}
    sar.base=b;sar.channels=channels;
    sar.due=arm_ticks()+(hz+99999)/100000;
    return;
fail:
    rk_pins_undo(&sar.setup);
}
static void sar_start(void){
    if(!sar.due||arm_ticks()<sar.due)return;
    uintptr_t b=sar.base;
    unsigned mask=sar.channels;
    rk_bits(rk.cru+0xa2c,SAR_PCLK,0);
    if(read32(rk.cru+0xa2c)&SAR_PCLK)goto fail;
    write32(b+4,32);write32(b+12,12);
    write32(b+0x94,200); // consecutive samples beyond the threshold
    for(unsigned i=0;i<SAR_KEYS;i++)if(mask&(1u<<i)){
        write32(b+0x14+4*i,sar.key[i].high);
        write32(b+0x54+4*i,sar.key[i].low);
        if(read32(b+0x14+4*i)!=sar.key[i].high||read32(b+0x54+4*i)!=sar.key[i].low)goto fail;
    }
    rk_bits(b+SAR_AUTO,mask,mask);
    rk_bits(b+SAR_HIGH,mask,mask);
    rk_bits(b+SAR_LOW,mask,mask);
    if(read32(b+SAR_AUTO)!=mask||read32(b+SAR_HIGH)!=mask||read32(b+SAR_LOW)!=mask||
       read32(b+0x94)!=200)goto disable;
    sar.due=0;
    rk_bits(b,0x3ff,0x50);
    if(!(read32(b)&0x40))goto disable;
    arm_device[sar.slot].driver="SARADC";
    return;
disable:
    rk_bits(b+SAR_LOW,mask,0);
    rk_bits(b+SAR_HIGH,mask,0);
    rk_bits(b+SAR_AUTO,mask,0);
fail:
    gic_route(SAR_IRQ,0);
    sar.base=sar.due=0;
    rk_pins_undo(&sar.setup);
}
static int sar_irq(unsigned id){
    if(id!=SAR_IRQ||!sar.base||sar.due)return 0;
    uintptr_t b=sar.base;
    unsigned high=read32(b+SAR_HIT_H)&sar.channels,low=read32(b+SAR_HIT_L)&sar.channels;
    unsigned bits=high|low;
    if(!bits)return 1;
    rk_bits(b+SAR_HIGH,bits,0);
    rk_bits(b+SAR_LOW,bits,0);
    write32(b+SAR_HIT_H,bits);
    write32(b+SAR_HIT_L,bits);
    // Resolve coalesced transitions using the latest sample. A held
    // button at startup supplies a level, never a fabricated press.
    unsigned press=low&~high,waiting=0;
    for(unsigned i=0;i<SAR_KEYS;i++){
        unsigned bit=1u<<i;
        if(high&low&bit){
            unsigned sample=read32(b+0x120+4*i)&4095;
            if(sample<sar.key[i].low)press|=bit;
            else if(sample<=sar.key[i].high){
                press|=sar.down&bit;
                waiting|=~sar.known&bit;
            }
        }
        if(press&sar.known&~sar.down&bit)sar.key[i].presses++;
    }
    sar.down=(sar.down&~bits)|press;
    sar.known|=bits&~waiting;
    rk_bits(b+SAR_HIGH,bits,press|waiting);
    rk_bits(b+SAR_LOW,bits,bits&~press);
    return 1;
}
