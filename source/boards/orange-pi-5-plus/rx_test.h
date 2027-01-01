#include "drivers/gpu/edid.h"
static void rx_fire(unsigned offset,unsigned bits){
    input[offset/4]|=bits;
    assert(hdmi_irq(RX_IRQ)&&rx.event);
    rx_dispatch();
}
static void rx_expire(void){
    assert(rx.due>now);
    now=rx.due-1;
    unsigned phase=rx.phase;
    rx_dispatch();assert(rx.phase==phase);
    now++;rx_dispatch();
}
static void check_rx(void *dt){
    rk_resources(dt);
    rx_attach(dt);
    assert(rx.base==0xfdee0000&&rx.direct&&!input_reads&&!input_writes);
    assert(strstr(board_hdmi(1),"firmware")&&!input_reads);
    pmu[0x290/4]=1<<18;
    mux_d[0]=0x5500;mux_d[1]=5;
    cru[0x8f4/4]=1<<10;
    assert(strstr(board_hdmi(1),"firmware")&&!input_reads);
    cru[0x8f4/4]=0;
    input[0x4414/4]=2;
    assert(strstr(board_hdmi(1),"busy")&&!input_writes);
    input[0x4414/4]=0;
    route_fail=1;
    assert(strstr(board_hdmi(1),"interrupt")&&!input_writes);
    route_fail=0;
    assert(strstr(board_hdmi(1),"starting")&&rx.phase==RX_LOW);
    rx_expire();
    assert(rx.phase==RX_BASE&&edid_bytes==128&&input[0x4428/4]==0x50);
    GpuTimings list;
    char name[32];unsigned rate;
    assert(edid_parse(&list,edid,128,1920,1080,name,&rate)&&rate==60);
    assert(!strcmp(name,"NativeOS RX")&&list.count==2&&list.mode[1].height==720);
    rx_expire();
    assert(rx.phase==RX_FAILED&&!rx.due&&!input[0x5014/4]);
    board_hdmi(1);rx_expire();
    rx_fire(0x5010,RX_TIMER);
    assert(rx.phase==RX_RESET);
    rx_expire();
    rx_expire();
    grf[0x384/4]|=1024;
    rx_expire();
    assert(rx.phase==RX_PROGRAM&&phy_writes==1);
    for(unsigned i=0;i<15;i++)rx_fire(0x5030,RX_WRITE);
    assert(rx.phase==RX_POWER&&phy_writes==15&&input[0xe4/4]==0x20fc);
    rx_expire();rx_expire();
    assert(rx.phase==RX_MEASURE&&input[0x50/4]==1);
    rx_expire();
    assert(rx.phase==RX_LINK&&!rx.due&&!rx.timing.width);
    input[0x150/4]=2;input[0x7c/4]=16;input[0x4454/4]=8;
    input[0x4458/4]=32;input[0x84/4]=37125;
    input[0x4434/4]=1920u<<16|1080;
    input[0x4438/4]=2200u<<16|1125;
    input[0x443c/4]=44u<<16|5;
    input[0x4440/4]=148u<<16|36;
    rx_fire(0x5030,RX_VALID);rx_expire();
    assert(rx.phase==RX_VIDEO&&rx.timing.hsync_start==2008&&rx.timing.vsync_end==1089);
    assert(!strcmp(board_hdmi(0),"HDMI IN 1920x1080 60 Hz"));
    check_capture();
    input[0x4458/4]|=128;
    rx_fire(0x5010,16);rx_expire();
    assert(!rx.timing.width&&strstr(rx.status,"progressive"));
    input[0x4458/4]=32;input[0x4438/4]=0;
    rx_fire(0x5030,RX_VALID);rx_expire();
    assert(!rx.timing.width&&strstr(rx.status,"unstable"));
    gpio[0x70/4]=1<<22;hdmi_level(2);
    assert(rx.phase==RX_WAIT&&!rx.due&&!input[0x50/4]);
    gpio[0x70/4]=0;hdmi_level(2);
    rx_expire();assert(rx.phase==RX_BASE);
    gpio[0x70/4]=1<<22;rx_expire();
    assert(rx.phase==RX_WAIT&&!rx.event&&!rx.due);
    board_hdmi(-1);
    assert(!rx.attached&&!hdmi_irq(RX_IRQ)&&!(input[0x4414/4]&2));
    pmu[0x290/4]=0;
    puts("PASS HDMI RX resource checks, EDID, PHY IRQs, timeout, timing and hot unplug");
}
