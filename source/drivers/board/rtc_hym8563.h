#include "arm_rtc.h"
#include "i2c_rk3588.h"

static RkI2c rtc_bus;
static unsigned rtc_slot;
static void rtc_attach(const void *dt){
    unsigned host=arm_count;
    int bus=i2c6_discover(dt,&rtc_bus),clock;
    if(bus<0||arm_count>=ARM_DEVICES)return;
    fdt_for_each_subnode(clock,dt,bus){
        if(!enabled_node(dt,clock)||fdt_node_check_compatible(dt,clock,"haoyu,hym8563")||
           prop(dt,clock,"reg")!=0x51)continue;
        rtc_slot=arm_count;
        device("Real-time clock",rtc_bus.base,0x080300,0,NULL);
        rtc_bus.mhz=i2c6_open(dt,bus,rtc_bus.base,rtc_bus.irq);
        if(rtc_bus.mhz)arm_device[host].driver="RK3x I2C";
        return;
    }
}
unsigned arm_probe_start(void){
    // Both control registers and the time in one burst. No alarm writes.
    return rk_i2c_read(&rtc_bus,0x51,0,5)?25:0;
}
int arm_probe_done(int timeout){
    int result=rk_i2c_complete(&rtc_bus,timeout);
    if(!result)return 0;
    const uint8_t *v=rtc_bus.data;
    if(result>0&&!(v[0]&0xa8)&&!(v[2]&128)&&!(v[4]&0xc0)){
        int sec=rtc_seconds(v+2);
        if(sec>=0){
            rtc_sync(sec,rtc_bus.sampled);
            arm_device[rtc_slot].driver="HYM8563";
            arm_log("I2C clock ready\n");
            return 1;
        }
    }
    arm_log("I2C clock unavailable\n");
    return 1;
}
