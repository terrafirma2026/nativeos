#include "rk3588_pwm.h"
// RK3588 TSADC. Channels 0..3 measure the package and CPU clusters.
// Center, GPU and NPU participate in cooling but never raise the CPU label.
enum { TS_CHANNELS=7, TS_ALL=127, TS_IRQ=429 };
typedef struct {unsigned rise,fall,duty;} CoolingStep;
static struct {
    uintptr_t base;
    unsigned sources,index,irq,level,armed;
    volatile unsigned pending;
    CoolingStep step[3];
} thermal;

// Piecewise-linear calibration at -40, 25, 85 and 125 degrees. Compare
// raw codes on the hot path and convert only the hottest CPU reading.
static unsigned ts_degrees(unsigned code){
    if(code<215||code>395)return 0;
    if(code>=350)return 85+((code-350)*40+22)/45;
    if(code>=285)return 25+((code-285)*60+32)/65;
    unsigned above=(code-215)*65;
    return above>2800?(above-2800+35)/70:0;
}
static unsigned ts_code(unsigned milli){
    if(milli<25000||milli>125000)return 0;
    if(milli>=85000)return 350+(milli-85000)*45/40000;
    return 285+(milli-25000)*65/60000;
}

static int cooling_steps(const void *dt,int n,int sensor){
    const fdt32_t *levels=dt_cells(dt,n,"cooling-levels",5);
    int zone=fdt_path_offset(dt,"/thermal-zones/package-thermal");
    const fdt32_t *id=dt_cells(dt,zone,"thermal-sensors",2);
    if(!id||!id[0]||id[1]||fdt32_to_cpu(id[0])!=fdt_get_phandle(dt,sensor)||!levels||levels[0])return 0;
    int maps=fdt_subnode_offset(dt,zone,"cooling-maps"),map;
    unsigned count=0;
    fdt_for_each_subnode(map,dt,maps){
        const fdt32_t *dev=dt_cells(dt,map,"cooling-device",3);
        if(!dev||!dev[0]||fdt32_to_cpu(dev[0])!=fdt_get_phandle(dt,n))continue;
        int trip=fdt_node_offset_by_phandle(dt,prop(dt,map,"trip"));
        unsigned high=prop(dt,trip,"temperature"),hyst=prop(dt,trip,"hysteresis");
        unsigned index=fdt32_to_cpu(dev[2]);
        if(index==UINT32_MAX)index=4;
        if(count==2||!index||index>4||!enabled_node(dt,trip)||
           fdt_parent_offset(dt,trip)!=fdt_subnode_offset(dt,zone,"trips")||!match(dt,trip,"type","active")||
           high>=85000||!hyst||hyst>=high||!ts_code(high-hyst))return 0;
        thermal.step[count++]=(CoolingStep){ts_code(high),ts_code(high-hyst),fdt32_to_cpu(levels[index])};
    }
    if(count!=2)return 0;
    CoolingStep *s=thermal.step;
    if(s[0].rise>s[1].rise){CoolingStep tmp=s[0];s[0]=s[1];s[1]=tmp;}
    return s[0].rise<s[1].rise&&s[0].duty&&s[0].duty<=s[1].duty&&s[1].duty<=255;
}

static void fan_discover(const void *dt,int sensor){
    int n=fdt_node_offset_by_compatible(dt,-1,"pwm-fan");
    const fdt32_t *p=dt_cells(dt,n,"pwms",4);
    if(!enabled_node(dt,n)||!p||p[1]||p[3]||arm_count>=ARM_DEVICES)return;
    int pwm=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(p[0]));
    uintptr_t base=rk_window(dt,pwm,0,0xfd8b0030,16);
    if(!base||fdt_node_check_compatible(dt,pwm,"rockchip,rk3588-pwm"))return;
    int active=thermal.sources==TS_ALL&&cooling_steps(dt,n,sensor)&&
        fan_attach(dt,n,pwm,base,fdt32_to_cpu(p[2]));
    device("Cooling fan",base,0x118000,0,active?"PWM3":NULL);
}

static void ts_alarm(unsigned code){
    if(!thermal.irq||thermal.armed==code)return;
    uintptr_t b=thermal.base;
    rk_bits(b+0x14,TS_ALL,0);
    write32(b+0x24,TS_ALL);
    thermal.armed=code;
    if(!code)return;
    for(unsigned i=0;i<TS_CHANNELS;i++)write32(b+0x6c+4*i,code);
    rk_bits(b+0x14,TS_ALL,TS_ALL);
}
static int thermal_irq(unsigned id){
    if(id!=TS_IRQ||!thermal.irq)return 0;
    rk_bits(thermal.base+0x14,TS_ALL,0);
    write32(thermal.base+0x24,TS_ALL);
    thermal.pending=1;
    return 1;
}
static inline unsigned ts_raw(unsigned i){
    return read32(thermal.base+0x2c+4*i)&511;
}
unsigned arm_temperature(void){
    if(!thermal.base)return 0;
    unsigned hottest=0,cpu=0,invalid=0;
    for(unsigned i=0;i<TS_CHANNELS;i++)if(thermal.sources&(1u<<i)){
        unsigned code=ts_raw(i);
        if(code<215||code>395){invalid=1;continue;}
        if(code>hottest)hottest=code;
        if(i<4&&code>cpu)cpu=code;
    }
    unsigned level=thermal.level;
    if(invalid)level=3;
    else{
        while(level<3&&hottest>=thermal.step[level].rise)level++;
        while(level>(fan.base?0:2)&&hottest<thermal.step[level-1].fall)level--;
    }
    arm_device[thermal.index].name=invalid?"Thermal sensors (no data)":
        level==3?"Thermal sensors (hot)":"Thermal sensors";
    thermal.level=level;
    fan_duty(level?thermal.step[level-1].duty:0);
    ts_alarm(level<3?thermal.step[level].rise:0);
    return ts_degrees(cpu);
}
static void thermal_dispatch(void){
    thermal.pending=0;
    thermal.armed=0;
    arm_temperature();
    arm_display_changed();
}

// Start only an idle controller with an explicit board shutdown policy.
// Firmware-owned auto mode is read-only, including its comparator routing.
static int ts_cold(const void *dt,int n,uintptr_t b){
    const fdt32_t *mode=dt_cells(dt,n,"rockchip,hw-tshut-mode",1);
    const fdt32_t *pol=dt_cells(dt,n,"rockchip,hw-tshut-polarity",1);
    unsigned limit=ts_code(prop(dt,n,"rockchip,hw-tshut-temp"));
    if(!mode||*mode||!pol||*pol||!limit||prop(dt,n,"assigned-clock-rates")!=2000000||
       read32(b+0x0c)||read32(b+0x14)||read32(b+0x18)||read32(b+0x1c))return 0;
    // CLKSEL41 selects xin24m / 12. Both periods are 2.5 ms at 2 MHz.
    rk_bits(rk.cru+0x3a4,0x1ff,0x10b);
    if((read32(rk.cru+0x3a4)&0x1ff)!=0x10b)return 0;
    rk_bits(rk.cru+0x830,2,0);
    if(!rk_clocks(12,3))return 0;
    write32(b+0x154,5000);write32(b+0x158,5000);
    write32(b+0x14c,4);write32(b+0x150,4);
    rk_bits(b+4,256,0);
    for(unsigned i=0;i<TS_CHANNELS;i++){
        write32(b+0x10c+4*i,limit);
        if(read32(b+0x10c+4*i)!=limit)return 0;
    }
    rk_bits(b+0x1c,TS_ALL,TS_ALL);
    rk_bits(b+0x0c,TS_ALL,TS_ALL);
    if((read32(b+0x1c)&read32(b+0x0c)&TS_ALL)!=TS_ALL)return 0;
    rk_bits(b+4,1,1);
    return read32(b+4)&1;
}
static void thermal_start(const void *dt){
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-tsadc");
    uintptr_t b=rk_window(dt,n,0,0xfec00000,0x15c);
    if(!b||arm_count>=ARM_DEVICES)return;
    thermal.index=arm_count;
    device("Thermal sensors",b,0x118000,spi(dt,n),NULL);
    if(spi(dt,n)!=TS_IRQ||!rk_clocks(1,2)||(read32(rk.cru+0xa30)&3))return;
    unsigned gated=rk_ungate(12,1);
    if(!rk_clocks(12,1))return;
    unsigned control=read32(b+4);
    int owned=!(control&1);
    if(control!=UINT32_MAX&&(!owned||ts_cold(dt,n,b))&&rk_clocks(12,3))
        thermal.sources=read32(b+0x0c)&TS_ALL;
    if(!thermal.sources){
        rk_regate(12,gated);
        return;
    }
    thermal.base=b;
    arm_device[thermal.index].driver=owned?"TSADC":"TSADC (firmware)";
    fan_discover(dt,n);
    thermal.step[2]=(CoolingStep){350,ts_code(83000),255};
    thermal.level=fan.base?0:2;
    if(owned&&gic_route(TS_IRQ,1)){
        thermal.irq=1;
        ts_alarm(thermal.step[thermal.level].rise);
    }
}
