// Orange Pi 5 Plus fan on PWM3 M1 (GPIO3_B2). The PMU clock also drives
// the adjacent LED. Leave the divider, parent and other channels alone.
static struct {
    uintptr_t base;
    uint32_t period,duty;
    uint64_t kick;
} fan;

static void fan_duty(unsigned level){
    if(!fan.base)return;
    uint64_t now=arm_ticks();
    // Give the motor a full-speed start. The desktop's existing telemetry
    // turn ends the boost, so no extra wakeup or wait is needed.
    if(!level)fan.kick=0;
    else if(!fan.duty)fan.kick=now+hz/2;
    if(now<fan.kick)level=255;
    unsigned duty=(fan.period*level+254)/255;
    if(fan.duty==duty)return;
    unsigned ctrl=read32(fan.base+12);
    write32(fan.base+12,ctrl|64);
    if(!fan.duty)write32(fan.base+4,fan.period);
    write32(fan.base+8,duty);
    write32(fan.base+12,11); // continuous, positive duty, latch on next period
    fan.duty=duty;
}

static int fan_attach(const void *dt,int n,int pwm,uintptr_t base,unsigned ns){
    int pins=fdt_node_offset_by_phandle(dt,prop(dt,pwm,"pinctrl-0"));
    const fdt32_t *pin=rk_cells(dt,pins,"rockchip,pins",4);
    int power=fdt_node_offset_by_phandle(dt,prop(dt,n,"fan-supply"));
    int node=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-ioc");
    uintptr_t ioc=rk_window(dt,node,0,0xfd5f0000,0xa138);
    int clock=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-cru");
    uintptr_t cru=rk_window(dt,clock,0,0xfd7c0000,0x30a08);
    if(!ioc||!cru||!pin||fdt32_to_cpu(pin[0])!=3||fdt32_to_cpu(pin[1])!=10||
       fdt32_to_cpu(pin[2])!=11||!enabled_node(dt,power)||
       fdt_node_check_compatible(dt,power,"regulator-fixed")||
       !fdt_getprop(dt,power,"regulator-always-on",NULL)||ns!=50000)return 0;
    unsigned mux=(read32(ioc+0x8068)>>8)&15;
    if(mux!=11){
        int bank=fdt_path_offset(dt,"gpio3");
        if(mux||!rk_window(dt,bank,0,0xfec40000,0x14)||!rk_clocks(1,2)||!rk_clocks(17,4)||
           ((read32(0xfec40008)|read32(0xfec40010))&(1u<<10)))return 0;
    }
    uintptr_t pmu=cru+0x30000;
    unsigned source=read32(pmu+0x308)>>9&3,gates=read32(pmu+0x800);
    if(source==3||(read32(pmu+0xa04)&0x3000)||(gates&0x80)||(read32(pmu+0x814)&1))return 0;
    if(source<2&&(gates&(0x10|(2u>>source))))return 0;
    unsigned saved=read32(pmu+0x804)&0x3000;
    if(saved)rk_bits(pmu+0x804,0x3000,0);
    if((read32(pmu+0x804)&0x3000)||read32(base+12)){
        if(saved)rk_bits(pmu+0x804,0x3000,saved);
        return 0;
    }
    static const unsigned mhz[]={100,50,24};
    fan.base=base;
    fan.period=ns/1000*mhz[source];
    fan_duty(255);
    if(!mux){
        rk_bits(ioc+0xa134,0x30,0);
        rk_bits(ioc+0x8068,0xf00,0xb00);
    }
    return 1;
}
