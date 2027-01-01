// Orange Pi 5 Plus fan on PWM3 M1 (GPIO3_B2). The PMU clock also drives
// the adjacent LED. Leave the divider, parent and other channels alone.
#include "rk3588_pins.h"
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
    static const RkPins pads={3,11,1,{{10,0}}};
    int power=fdt_node_offset_by_phandle(dt,prop(dt,n,"fan-supply"));
    if(rk.cru_size<0x30a08||!enabled_node(dt,power)||
       fdt_node_check_compatible(dt,power,"regulator-fixed")||
       !fdt_getprop(dt,power,"regulator-always-on",NULL)||ns!=50000||
       !rk_pins_declared(dt,pwm,&pads))return 0;
    uintptr_t pmu=rk.cru+0x30000;
    unsigned source=read32(pmu+0x308)>>9&3,gates=read32(pmu+0x800);
    if(source==3||(read32(pmu+0xa04)&0x3000)||(gates&0x80)||(read32(pmu+0x814)&1))return 0;
    if(source<2&&(gates&(0x10|(2u>>source))))return 0;
    unsigned saved=read32(pmu+0x804)&0x3000;
    if(saved)rk_bits(pmu+0x804,0x3000,0);
    if((read32(pmu+0x804)&0x3000)||read32(base+12)||!rk_pins_set(&pads)){
        if(saved)rk_bits(pmu+0x804,0x3000,saved);
        return 0;
    }
    static const unsigned mhz[]={100,50,24};
    fan.base=base;
    fan.period=ns/1000*mhz[source];
    fan_duty(255);
    return 1;
}
