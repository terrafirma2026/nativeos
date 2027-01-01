#include "drivers/board/rtc_hym8563.h"

static void clock_irq(unsigned flags){
    i2c6[7]|=flags;
    assert((i2c6[6]&flags)&&rk_i2c_irq(&rtc_bus,355)&&!i2c6[7]);
}
static void clock_begin(const void *dt,unsigned count){
    arm_count=count;
    clock_offset=0;
    now=4000;
    i2c6[0]=0x100;
    i2c6[1]=123;
    rtc_attach(dt);
    assert(arm_count==count+2&&rtc_slot==count+1&&arm_probe_start()==25);
    assert(arm_device[count].driver&&!arm_device[count+1].driver);
    assert(i2c6[0]==0x24b&&i2c6[2]==0x10000a2&&i2c6[3]==0x1000000);
    assert(!rk_i2c_irq(&rtc_bus,354)&&!rk_i2c_read(&rtc_bus,1,2,1));
}
static void clock_end(void){
    assert(rtc_bus.result&&!i2c6[6]&&i2c6[0]==0x100&&i2c6[1]==123);
    assert(arm_probe_done(0));
    assert(!rtc_bus.phase&&!rtc_bus.result&&!rk_i2c_irq(&rtc_bus,355));
}
static void check_rtc(const void *dt){
    unsigned count=arm_count;
    uint64_t before=now;
    rk_resources(dt);
    uint32_t enable=pmuclk[0x814/4],pm=pmuclk[0x800/4];
    pmuclk[0x814/4]=pmuclk[0x800/4]=0;
    memset(ioc0,0,sizeof ioc0);
    memset(i2c6,0,sizeof i2c6);
    cru[0x828/4]|=8192;cru[0x82c/4]|=32;
    struct {uint32_t *reg,bit;} denied[]={
        {cru+0x804/4,2},{cru+0xa28/4,8192},{cru+0xa2c/4,32},
        {gpio0+3,128},{gpio0+5,256},{ioc0+0x4008/4,4096},
        {i2c6,1},{i2c6+6,32},{pmuclk+0x814/4,32}
    };
    for(unsigned i=0;i<sizeof denied/sizeof *denied;i++){
        arm_count=count;
        *denied[i].reg|=denied[i].bit;
        rtc_attach(dt);
        assert(!rtc_bus.phase&&arm_count==count+2&&!arm_device[count].driver);
        assert((cru[0x828/4]&8192)&&(cru[0x82c/4]&32));
        *denied[i].reg&=~denied[i].bit;
    }
    arm_count=count;route_fail=1;rtc_attach(dt);route_fail=0;
    assert(!rtc_bus.phase&&!i2c6[6]&&!arm_device[count].driver);
    assert(!ioc0[0x4008/4]&&!ioc0[0x400c/4]);
    clock_begin(dt,count);
    clock_irq(64);clock_irq(32);clock_end();
    assert(ioc0[0x4008/4]==0x8000&&ioc0[0x400c/4]==8);
    assert(ioc0[0x8014/4]==0x9000&&ioc0[0x8018/4]==9);
    assert(ioc0[0x4044/4]==128&&ioc0[0x4048/4]==1);
    for(unsigned bad=0;bad<8;bad++){
        cru[0x398/4]=(bad&1)<<11;
        clock_begin(dt,count);
        assert(i2c6[1]==(bad&1?79:159)*0x10001);
        clock_irq(16);
        assert(i2c6[0]==0x263&&i2c6[5]==5&&i2c6[6]==72);
        i2c6[128]=0x59590000;
        i2c6[129]=0x23;
        if(bad==1)i2c6[128]|=0x20;
        if(bad==2)i2c6[128]|=0x800000;
        if(bad==3)i2c6[129]=0x24;
        if(bad==4)i2c6[129]=0x52;
        if(bad==5)i2c6[128]=0x5a000000;
        if(bad==6)i2c6[128]|=8;
        clock_irq(bad==7?72:8);
        assert(i2c6[6]==32&&(i2c6[0]&16)&&!rtc_bus.result);
        clock_irq(32);
        now+=2000;
        clock_end();
        assert(arm_clock(6)==(bad?6:1));
        assert(!!arm_device[count+1].driver==!bad);
    }
    clock_begin(dt,count);
    clock_irq(64);clock_irq(32);
    clock_end();
    assert(arm_clock(5)==5);
    for(unsigned phase=0;phase<3;phase++){
        clock_begin(dt,count);
        if(phase>0)clock_irq(16);
        if(phase>1)clock_irq(8);
        now+=24;assert(!arm_probe_done(0));assert(rtc_bus.phase);
        now++;assert(arm_probe_done(1));
        assert(!rtc_bus.phase&&!i2c6[6]&&!rk_i2c_irq(&rtc_bus,355)&&arm_clock(5)==5);
    }
    static _Alignas(8) unsigned char copy[512*1024];
    assert(!fdt_open_into(dt,copy,sizeof copy));
    int clock=fdt_node_offset_by_compatible(copy,-1,"haoyu,hym8563");
    assert(!fdt_setprop_string(copy,clock,"status","disabled"));
    arm_count=count;
    rtc_attach(copy);assert(!arm_probe_start());
    assert(arm_count==count+1&&!arm_device[count].driver&&!rtc_bus.phase);
    int host=fdt_path_offset(copy,"i2c6");
    assert(!fdt_setprop_string(copy,host,"status","disabled"));
    arm_count=count;
    rtc_attach(copy);assert(!arm_probe_start());
    assert(arm_count==count&&!rtc_bus.phase);
    arm_count=count;now=before;
    pmuclk[0x814/4]=enable;pmuclk[0x800/4]=pm;
    puts("PASS I2C6 ownership, two parent rates, HYM8563 rollover, low voltage, NACK and lost IRQs");
}
