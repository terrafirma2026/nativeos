#include "skl_fixture.h"
static volatile uint8_t *regs=(volatile uint8_t *)hw;
static SklModeset tx;
static int run(int revert){
    for(unsigned i=0;i<250;i++){
        uint32_t before=R(0x60000),pipe=R(0x70008),ddi=R(0x60400);
        uint32_t port=R(0x64100),transport=R(0x64140);
        int rc=skl_mode_step(&tx,now,revert);
        if(R(0x60000)!=before){
            assert(!pipe&&!(ddi>>28)&&!(port>>31)&&(port&128)&&!(transport>>31));
            flips++;
        }
        if(rc){R(0x64110)&=~0x52000000u;return rc;}
        assert(tx.delay_us>0&&tx.delay_us<=16000);
        hardware(tx.applying_old);
        unsigned delay=tx.delay_us;
        assert(!skl_mode_step(&tx,now,0)&&tx.delay_us==delay);
        now+=delay;
    }
    assert(0);return -1;
}
static void original(void){
    assert(!sink_pattern);
    snapshot[0x70040/4]=R(0x70040);
    for(unsigned i=0;i<5;i++)snapshot[0x64114/4+i]=R(0x64114+i*4);
    assert(!memcmp(hw,snapshot,sizeof hw));
}
static void reject(unsigned addr,uint32_t mask){
    R(addr)^=mask;
    assert(!skl_mode_prepare(&tx,regs,0,&screen,&hd));
    R(addr)^=mask;
}
int main(void){
    (void)skl_flip;
    sink_start();
    GpuTiming current;
    assert(skl_mode_current(regs,0,&screen,&current)&&current.clock_khz==148500);
    assert(current.htotal==2200&&current.vtotal==1125&&timing_millihz(&current)==60000);
    assert(skl_mode_prepare(&tx,regs,0,&screen,&hd));
    original();
    defers=2;
    assert(run(0)==1&&flips==1&&requests>10);
    Display smaller=screen;smaller.width=1280;smaller.height=720;
    assert(skl_mode_current(regs,0,&smaller,&current)&&current.clock_khz==74250);
    assert(timing_millihz(&current)==60000&&R(0x70188)==120);
    assert(run(1)==2&&flips==2);original();
    sink_start();
    assert(skl_mode_prepare(&tx,regs,0,&screen,&full50)&&run(0)==1);
    assert(skl_mode_current(regs,0,&screen,&current)&&timing_millihz(&current)==50000);
    assert(run(1)==2);original();
    sink_start();fail_train=1;
    assert(skl_mode_prepare(&tx,regs,0,&screen,&hd)&&run(0)==2&&flips==2);
    original();
    sink_start();defers=10;
    assert(skl_mode_prepare(&tx,regs,0,&screen,&hd)&&run(0)==2&&!flips);
    original();
    sink_start();dead=1;
    assert(skl_mode_prepare(&tx,regs,0,&screen,&hd)&&run(0)==-1&&!flips&&requests<=41);
    sink_start();stall=1;
    assert(skl_mode_prepare(&tx,regs,0,&screen,&hd)&&run(0)==-1&&!flips);
    original();
    sink_start();
    assert(skl_mode_prepare(&tx,regs,0,&screen,&hd)&&run(1)==2&&!requests);
    assert(skl_mode_prepare(&tx,regs,0,&screen,&hd));
    assert(!skl_mode_step(&tx,now,0)&&tx.aux_busy);
    hardware(tx.applying_old);now+=tx.delay_us;
    assert(run(1)==2&&!flips);original();
    reject(0x6c060,256);reject(0x6c05c,1u<<16);reject(0x6c058,32u<<6);
    reject(0x6c060,1);reject(0x46000,1);reject(0x70008,1);reject(0x46000,1u<<26);
    reject(0x71008,0x80000000);reject(0x64140,1u<<27);
    reject(0x45404,1);reject(0x64110,1u<<31);reject(0x650c0,4);
    reject(0x60400,1u<<24);reject(0x60400,1u<<20);reject(0x60410,1);
    reject(0x70240,1);reject(0x70248,1u<<31);reject(0x7027c,1u<<16);
    reject(0xc4000,1u<<21);reject(0xc4000,1u<<22);reject(0x67000,1u<<31);
    GpuTiming bad=hd;bad.vsync_end=bad.vtotal;
    assert(!skl_mode_prepare(&tx,regs,0,&screen,&bad));
    bad=hd;bad.clock_khz=UINT32_MAX;
    assert(!skl_mode_prepare(&tx,regs,0,&screen,&bad));
    original();
    puts("SKL DP: 1080p60 to 720p60 and 1080p50, AUX retry, training failure and restore passed");
}
