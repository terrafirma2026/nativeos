// RK3588 HDMI input. Only a local request may present an EDID to the source.
// GRF writes are masked. The receiver's own register file uses plain writes.
#include "timing.h"
enum { RX_IRQ=210, RX_TIMER=1u<<26, RX_WRITE=1u<<10, RX_CLOCK=48, RX_VALID=2 };
enum { RX_OFF, RX_WAIT, RX_LOW, RX_BASE, RX_RESET, RX_SELECT, RX_SRAM, RX_PROGRAM,
       RX_POWER, RX_ENABLE, RX_LINK, RX_MEASURE, RX_VIDEO, RX_FAILED };
static struct {
    uintptr_t base;
    unsigned phase,step,attached,low,direct,pins,audio;
    volatile unsigned event;
    volatile uint64_t due;
    GpuTiming timing;
    char name[40];
    const char *status;
} rx;

static unsigned rx_read(unsigned offset){return read32(rx.base+offset);}
static void rx_write(unsigned offset,unsigned value){write32(rx.base+offset,value);}
static void rx_set(unsigned offset,unsigned mask,unsigned value){
    rx_write(offset,(rx_read(offset)&~mask)|value);
}
static const RkPins rx_pins={3,5,3,{{26,0},{27,0},{28,0}}};
static void rx_attach(const void *dt){
    if(!hdmi[2].regs||!arm_device[hdmi[2].index].driver)return;
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-hdmirx-ctrler");
    uintptr_t b=rk_window(dt,n,0,0xfdee0000,0x510c);
    if(!b||!rk_domain(dt,n,RK_VO1)||named_spi(dt,n,"hdmi")!=RX_IRQ||named_spi(dt,n,"dma")!=211)return;
    int grf=fdt_node_offset_by_phandle(dt,prop(dt,n,"rockchip,grf"));
    int vo=fdt_node_offset_by_phandle(dt,prop(dt,n,"rockchip,vo1-grf"));
    int io=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-ioc");
    if(!rk_window(dt,grf,0,0xfd58c000,0x388)||!rk_window(dt,vo,0,0xfd5a8000,12)||
       !rk_window(dt,io,0,0xfd5f0000,0x8080)||rk.cru_size<0x30814)return;
    rx.pins=rk_pins_declared(dt,n,&rx_pins);
    rx.low=fdt_getprop(dt,n,"hpd-is-active-low",NULL)!=NULL;
    rx.direct=!fdt_getprop(dt,n,"iommus",NULL)&&!fdt_getprop(dt,n,"dma-ranges",NULL);
    rx.base=b;
}
static int rx_clocked(void){
    // Check power, bus resets and the shared 24 MHz PHY reference.
    return rx.base&&rk_powered(RK_VO1)&&rk_clocks(74,4)&&
        rk_clocks(59,0x1237)&&rk_clocks(61,0xe00)&&rk_clocks(65,0x100)&&
        !(read32(rk.cru+0xaec)&128)&&!(read32(rk.cru+0xaf4)&0xe00)&&
        !(read32(rk.cru+0xb04)&0x100)&&!(read32(rk.cru+0x30810)&0x800)&&
        !(read32(rk.cru+0x3033c)&0x7f);
}
static int rx_ready(void){
    return rx_clocked()&&rk_pins_ready(&rx_pins);
}
#include "rk3588_capture.h"
static void rx_status(const char *s){
    rx.status=s;
    arm_device[hdmi[2].index].name=s;
    arm_display_changed();
}
static void rx_hpd(unsigned high){
    rx_set(0x580,3,high?1:2);
    rx_set(0x50,1,high^rx.low);
}
// The status read must precede W1C. Disarm before advancing the state,
// so a second edge cannot complete a later PHY operation.
static void rx_mask(void){
    rx_write(0x5014,0);rx_write(0x5034,0);
}
static void rx_arm(unsigned timer,unsigned phy){
    for(unsigned i=0;i<2;i++){
        rx_read(0x5010);rx_write(0x5018,RX_TIMER|RX_CLOCK);
        rx_read(0x5030);rx_write(0x5038,RX_WRITE|RX_VALID);
    }
    rx.event=0;
    rx_write(0x5014,timer);rx_write(0x5034,phy);
}
static int rx_irq(unsigned id){
    if(id==CAP_IRQ)return capture_irq();
    if(id!=RX_IRQ||!rx.attached)return 0;
    unsigned a=rx_read(0x5010)&rx_read(0x5014);
    unsigned b=rx_read(0x5030)&rx_read(0x5034);
    if(a||b){
        rx_mask();
        rx_write(0x5018,a);rx_write(0x5038,b);
        rx.event=1;
    }
    return 1;
}
static void rx_after(unsigned phase,unsigned us){
    rx.phase=phase;
    rx.due=us?arm_ticks()+(hz*us+999999)/1000000:0;
}
static void rx_idle(unsigned phase,const char *message){
    capture_finish(1);
    rx_mask();rx_hpd(0);
    rx.event=0;rx.timing=(GpuTiming){0};
    rx_after(phase,0);
    rx_status(message);
}
static void rx_plug(unsigned up){
    if(!rx.attached||rx.phase==RX_OFF)return;
    if(!up){rx_idle(RX_WAIT,"HDMI IN (no 5V)");return;}
    rx_idle(RX_LOW,"HDMI IN (starting)");
    rx_after(RX_LOW,150000);
}
const char *board_hdmi(int action){
    if(!rx.base)return "HDMI IN unavailable in board description";
    if(waiting_rx){
        if(action>=0)return "HDMI IN powering up";
        waiting_rx=0;
        return "HDMI IN off";
    }
    if(action<0){
        if(channel_live(&shot.channel))return board_capture_stop(1);
        board_release_frame();
    }
    if(!action&&shot.stream){
        static char status[64];
        memcpy(status,"HDMI IN streaming, ",19);
        char *p=hdmi_number(status+19,shot.sequence);
        const char *suffix=shot.ready?" frames, frame ready":" frames";
        do{*p++=*suffix;}while(*suffix++);
        return status;
    }
    if(!action)return rx.status?rx.status:"HDMI IN off";
    if(action>0&&!rx.attached&&rk_power_start(&vo_power)){
        waiting_rx=1;
        return "HDMI IN powering up";
    }
    if(!rx_clocked())return "HDMI IN needs firmware power and clocks";
    if(action<0){
        if(rx.attached){
            rx_idle(RX_OFF,"HDMI IN off");
            if(gic_route(RX_IRQ,0))rx.attached=0;
            arm_device[hdmi[2].index].driver="5V sense";
        }
        return "HDMI IN off";
    }
    if(rx.phase!=RX_OFF&&rx.phase!=RX_FAILED)return rx.status;
    // Never take over an active stream, DDC access or another interrupt owner.
    if((rx_read(0x4414)&2)||rx_read(0x440c)||(rx_read(0x4428)&0x180)||
       (rx_read(0x580)&1))return "HDMI IN busy";
    static const uint16_t masks[]={0x5014,0x5024,0x5034,0x5044,0x5054,0x5084,0x5094,0x50a4,0x50c4,0x5104};
    for(unsigned i=0;i<sizeof masks/sizeof *masks;i++)if(rx_read(masks[i]))return "HDMI IN IRQ busy";
    if(!rx.attached&&!gic_route(RX_IRQ,1))return "HDMI IN interrupt unavailable";
    if(!rk_pins_ready(&rx_pins)&&(!rx.pins||!rk_pins_set(&rx_pins))){
        if(!rx.attached)gic_route(RX_IRQ,0);
        return "HDMI IN pins unavailable";
    }
    rx.attached=1;
    arm_device[hdmi[2].index].driver="HDMI RX";
    rx.phase=RX_WAIT;
    rx_plug(!(read32(hdmi[2].regs+0x70)&(1u<<22)));
    return rx.status;
}

// NativeOS RGB sink. EDID 1.4 detailed timings are 1080p60 and 720p60.
// Only offer stereo LPCM when the I2S7 input route is present.
static void rx_edid(void){
    static const uint8_t data[126]={
        0,255,255,255,255,255,255,0,0x38,0x33,1,0,0,0,0,0,1,36,1,4,
        0xa2,0,0,120,6,0xee,0x91,0xa3,0x54,0x4c,0x99,0x26,0x0f,0x50,0x54,
        0,0,0,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
        0x02,0x3a,128,24,0x71,56,45,0x40,88,44,0x45,0,0,0,0,0,0,30,
        0x01,0x1d,0,114,0x51,208,30,0x20,110,40,0x55,0,0,0,0,0,0,30,
        0,0,0,252,0,'N','a','t','i','v','e','O','S',' ','R','X',10,' ',
        0,0,0,16
    };
    // CTA video modes, stereo LPCM 48 kHz / 16 bits, front speakers,
    // HDMI vendor block. Leave Basic Audio clear (no 32 or 44.1 kHz).
    static const uint8_t cta[127]={2,3,21,0,0x42,0x90,4,0x23,9,4,1,
        0x83,1,0,0,0x65,3,12,0,0x10,0};
    rx_set(0x4428,511,0xd0);
    for(unsigned block=0;block<=rx.audio;block++){
        unsigned sum=0;
        for(unsigned i=0;i<127;i++){
            unsigned v=block?cta[i]:i==126?rx.audio:data[i];
            rx_write(0x4424,v);sum+=v;
        }
        rx_write(0x4424,(-sum)&255);
    }
    rx_set(0x4428,0x180,0);
}
// Each PHY write advances on its own completion interrupt.
static void rx_program(void){
    static const uint8_t analog[]={2,3,2,2,3,2,0,1,0,0};
    static const uint16_t cdr[][2]={{0x20e9,0x52da},{0x20ea,0x43cd},{0x20eb,0x35b3},
                                   {0x20fb,0x2799},{0x20fc,0x1b65}};
    unsigned i=rx.step++;
    if(i==sizeof analog+sizeof cdr/sizeof *cdr){
        rx_set(0xc0,2,0);
        rx_after(RX_POWER,10000);
        return;
    }
    unsigned reg=0x4f,val;
    if(i<sizeof analog)val=analog[i];
    else{i-=sizeof analog;reg=cdr[i][0];val=cdr[i][1];}
    rx_after(RX_PROGRAM,20000);
    rx_arm(0,RX_WRITE);
    rx_write(0xe4,reg);rx_write(0xe8,val);rx_write(0xf0,2);
}
static int rx_locked(void){
    return (rx_read(0x150)&2)&&(rx_read(0x4454)&8)&&(rx_read(0x7c)&16);
}
static void rx_measure(void){
    unsigned mode=rx_read(0x4458),active=rx_read(0x4434),total=rx_read(0x4438);
    unsigned sync=rx_read(0x443c),back=rx_read(0x4440),khz=rx_read(0x84);
    unsigned w=active>>16,h=active&65535,x=total>>16,y=total&65535;
    unsigned hs=sync>>16,vs=sync&65535,hb=back>>16,vb=back&65535;
    unsigned depth=(mode>>3)&15;
    if((mode&0x87)||depth!=4){
        rx_status("HDMI IN (requires progressive RGB8)");return;
    }
    if(!rx_locked()||active!=rx_read(0x4434)||total!=rx_read(0x4438)||mode!=rx_read(0x4458)||
       w<100||w>4096||h<100||h>2160||!hs||!vs||!hb||!vb||
       w+hs+hb>=x||h+vs+vb>=y||!khz||khz>150000){
        rx_status("HDMI IN (unstable timing)");return;
    }
    GpuTiming t={w,h,khz*4,x,x-hb-hs,x-hb,y,y-vb-vs,y-vb,0};
    unsigned rate=timing_millihz(&t);
    if(rate<20000||rate>240000){rx_status("HDMI IN (invalid rate)");return;}
    rx.timing=t;
    memcpy(rx.name,"HDMI IN ",8);
    char *s=hdmi_number(rx.name+8,w);*s++='x';
    s=hdmi_number(s,h);*s++=' ';
    s=hdmi_number(s,(rate+500)/1000);
    memcpy(s," Hz",4);
    rx_status(rx.name);
    rx.phase=RX_VIDEO;
}
static void rx_dispatch(void){
    unsigned event=rx.event;
    capture_finish(event);
    if(!event&&(!rx.due||arm_ticks()<rx.due))return;
    rx.event=0;rx.due=0;
    if(read32(hdmi[2].regs+0x70)&(1u<<22)){rx_plug(0);return;}
    switch(rx.phase){
    case RX_LOW:
        rk_bits(0xfd5a8008,6,6);
        rx_edid();
        rx_set(0x164,65535,0x8015);
        rx_set(0x5c0,255,1);
        rx_after(RX_BASE,20000);
        rx_arm(RX_TIMER,0);
        rx_write(0x28,428571429);
        return;
    case RX_BASE:
        if(!event)break;
        rx_set(0x60,0x7fff0e00,0x20200);
        rx_set(0x210,3,1);
        rx_set(0x760,0xf007fff,0xb000010);
        rx_set(0x270,0x103,0x103);
        rx_set(0x580,1,1);
        rx_set(0xc0,0x18e01,0x8001);
        rx_after(RX_RESET,100);
        return;
    case RX_RESET:
        rx_set(0xc0,1,0);
        rx_after(RX_SELECT,100);
        return;
    case RX_SELECT:
        rx_write(0xe0,3);
        rx_after(RX_SRAM,10000);
        return;
    case RX_SRAM:
        if(!(read32(0xfd58c384)&1024))break;
        rk_bits(0xfd58c304,2,2);
        rx.step=0;
        rx_program();
        return;
    case RX_PROGRAM:
        if(!event)break;
        rx_program();
        return;
    case RX_POWER:
        if(rx_read(0xc8)&1)break;
        rx_set(0xc0,256,0);
        rx_after(RX_ENABLE,50000);
        return;
    case RX_ENABLE:
        if(rx_read(0xc8)&3)break;
        rx_hpd(1);
        // Fall through to sample the signal after enabling edge reports.
    case RX_VIDEO:
    case RX_LINK:
    case RX_MEASURE:
        rx.timing=(GpuTiming){0};
        if(event||rx.phase==RX_ENABLE){
            rx_arm(RX_CLOCK,RX_VALID);
            rx_after(RX_MEASURE,150000);
            rx_status("HDMI IN (acquiring)");
        }else{
            rx.phase=RX_LINK;
            if(rx_locked())rx_measure();
            else rx_status("HDMI IN (no lock)");
        }
        return;
    default:return;
    }
    rx_idle(RX_FAILED,"HDMI IN (startup timeout)");
}
