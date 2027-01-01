// Cable sensing runs independently of the video and capture engines.
#include "drivers/board/rk3588_pins.h"
#include "drivers/board/rk3588_power.h"
static const RkPins hpd_pins[2]={
    {1,5,1,{{5,0}}},{1,5,1,{{6,0}}}
};
typedef struct {
    uintptr_t regs;
    unsigned index,irq,hpd;
    volatile unsigned masked;
} HdmiPort;
ArmConnector arm_ports[BOARD_OUTPUTS];
unsigned arm_port_revision;
static HdmiPort hdmi[3]; // two TX sense lines and RX 5 V detect
static volatile uint64_t hdmi_due;
static char *hdmi_number(char *out,unsigned value){
    unsigned div=1;
    while(value/div>=10)div*=10;
    do{*out++='0'+value/div;value%=div;div/=10;}while(div);
    return out;
}
static RkPower vo_power,vop_power;
static unsigned waiting_tx,waiting_rx;
#include "rk3588_rx.h"
#include "rk3588_ddc.h"
#include "rk3588_vop.h"

static void hdmi_discover(const void *dt){
    rk_power_bind(&vo_power,dt,RK_VO1);
    rk_power_bind(&vop_power,dt,RK_VOP);
    int ioc=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-ioc");
    int mux=rk_window(dt,ioc,0,0xfd5f0000,0x8038)!=0;
    int n=-1;
    while((n=fdt_node_offset_by_compatible(dt,n,"rockchip,rk3588-dw-hdmi-qp"))>=0){
        if(!enabled_node(dt,n)||arm_count==ARM_DEVICES)continue;
        uintptr_t base=reg_address(dt,n,0);
        if(base!=0xfde80000&&base!=0xfdea0000)continue;
        unsigned i=base==0xfdea0000,irq=named_spi(dt,n,"hpd");
        int grf=fdt_node_offset_by_phandle(dt,prop(dt,n,"rockchip,grf"));
        uint64_t len=0;
        if(mux&&irq==392+i&&enabled_node(dt,grf)&&
           !fdt_node_check_compatible(dt,grf,"rockchip,rk3588-sys-grf")&&
           reg_range(dt,grf,0,&len)==0xfd58c000&&len>=0x388){
            hdmi[i]=(HdmiPort){.regs=0xfd58c000,.index=arm_count,.irq=irq,
                .hpd=rk_pins_declared(dt,n,hpd_pins+i)};
            ddc_discover(dt,n,i,base);
        }
        device(i?"HDMI OUT 1":"HDMI OUT 0",base,0x038000,irq,NULL);
    }
    n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-hdmirx-ctrler");
    if(!enabled_node(dt,n)||reg_address(dt,n,0)!=0xfdee0000||arm_count==ARM_DEVICES)return;
    unsigned index=arm_count;
    device("HDMI IN",0xfdee0000,0x040000,named_spi(dt,n,"dma"),NULL);
    int len;
    const fdt32_t *sense=fdt_getprop(dt,n,"hpd-gpios",&len);
    // Orange Pi 5 Plus uses active-low GPIO1_C6. Reject other wiring.
    if(!sense||len!=12||fdt32_to_cpu(sense[1])!=22||fdt32_to_cpu(sense[2])!=1)return;
    int bank=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(sense[0]));
    uint64_t size=0;
    if(mux&&enabled_node(dt,bank)&&!fdt_node_check_compatible(dt,bank,"rockchip,gpio-bank")&&
       reg_range(dt,bank,0,&size)==0xfec20000&&size>=0x7c&&spi(dt,bank)==310&&rk_gpio_node(dt,1))
        hdmi[2]=(HdmiPort){.regs=0xfec20000,.index=index,.irq=310};
}
static void hdmi_mask(unsigned i,unsigned mask){
    uintptr_t base=hdmi[i].regs;
    if(i==2){
        unsigned bit=1u<<6;
        rk_bits(base+0x1c,bit,mask?bit:0);
        if(mask)rk_bits(base+0x64,bit,bit);
    }else{
        unsigned clear=1u<<(12+2*i);
        rk_bits(base+0x308,3*clear,mask?2*clear:clear);
    }
}
static void hdmi_level(unsigned i){
    static const char *const names[][2]={
        {"HDMI OUT 0 (absent)","HDMI OUT 0 (present)"},
        {"HDMI OUT 1 (absent)","HDMI OUT 1 (present)"},
        {"HDMI IN (no 5V)","HDMI IN (5V)"}
    };
    uintptr_t base=hdmi[i].regs;
    unsigned up=i==2?!(read32(base+0x70)&(1u<<22)):(read32(base+0x384)>>(16+i*8))&1;
    arm_device[hdmi[i].index].name=names[i][up];
    if(i==2)rx_plug(up);
    else{
        ArmConnector *port=arm_ports+i;
        port->sensed=1;
        port->present=up;
        port->model[0]=0;
        port->sink=0;
        arm_port_revision++;
        unsigned bit=1u<<i;
        waiting_tx&=~bit;
        if(up&&ddc[i].base&&!ddc[i].video&&!ddc[i].due){
            int wait=rk_power_start(&vo_power);
            if((wait||rk_powered(RK_VO1))&&(vop.wired&bit)&&!hw.fb.pixels&&!arm_extra.pixels)
                wait|=rk_power_start(&vop_power);
            if(wait){waiting_tx|=bit;return;}
        }
        ddc_plug(i,up);
    }
}
static void hdmi_start(void){
    for(unsigned i=0;i<3;i++){
        HdmiPort *p=hdmi+i;
        uintptr_t base=p->regs;
        if(!base)continue;
        unsigned gate=0;
        if(i==2){
            if(!rk_gpio_live(1)||rk_mux(1,22))continue;
            gate=rk_ungate(16,0x4000);
            if(!rk_clocks(16,0x4000))goto release;
            unsigned v=read32(base+0x78);
            if(v!=0x01000c2b&&v!=0x0101157c&&v!=0x010219c8)goto release;
            // Leave a shared GPIO bank alone if any line has another owner.
            if((read32(base+0x0c)&64)||read32(base+0x10)||read32(base+0x14))goto release;
        }
        RkPinChange change={0};
        unsigned mask=i==2?64:2u<<(12+2*i);
        if(!rk_field(&change,base+(i==2?0x1c:0x308),mask,mask)||
           !gic_route(p->irq,1)){
            rk_pins_undo(&change);
            goto release;
        }
        if(i==2){
            rk_bits(base+0x64,64,64);
            rk_bits(base+0x24,64,64);
            rk_bits(base+0x34,64,64);
            rk_bits(base+0x14,64,64);
        }else{
            unsigned sense=1u<<(12+i);
            if((!rk_pins_ready(hpd_pins+i)&&(!p->hpd||!rk_pins_apply(&change,hpd_pins+i)))||
               !rk_field(&change,base+0x31c,sense,sense)){
                rk_pins_undo(&change);
                gic_route(p->irq,0);
                continue;
            }
        }
        arm_device[p->index].irq=p->irq;
        arm_device[p->index].driver=i==2?"5V sense":"HPD";
        hdmi_mask(i,0);
        hdmi_level(i);
        continue;
release:
        rk_regate(16,gate);
    }
}
static int hdmi_irq(unsigned id){
    if(vop_irq(id)||rx_irq(id)||ddc_irq(id))return 1;
    for(unsigned i=0;i<3;i++){
        HdmiPort *p=hdmi+i;
        if(!p->regs||p->irq!=id||!arm_device[p->index].driver)continue;
        hdmi_mask(i,1);
        p->masked=1;
        if(!hdmi_due)hdmi_due=arm_ticks()+hz/20;
        return 1;
    }
    return 0;
}
void board_detect(void){
    for(unsigned i=0;i<2;i++)
        if(arm_ports[i].sensed&&!hdmi[i].masked&&!ddc[i].due)hdmi_irq(hdmi[i].irq);
}
static void hdmi_dispatch(void){
    if(arm_ticks()<hdmi_due)return;
    hdmi_due=0;
    for(unsigned i=0;i<3;i++)if(hdmi[i].masked){
        hdmi[i].masked=0;
        hdmi_mask(i,0);
        hdmi_level(i);
    }
    arm_display_changed();
}

static uint64_t hdmi_deadline(uint64_t due){
    if(vo_power.due&&vo_power.due<due)due=vo_power.due;
    if(vop_power.due&&vop_power.due<due)due=vop_power.due;
    if(vop.due&&vop.due<due)due=vop.due;
    if(hdmi_due&&hdmi_due<due)due=hdmi_due;
    if(rx.due&&rx.due<due)due=rx.due;
    return ddc_next&&ddc_next<due?ddc_next:due;
}
static inline int hdmi_pending(void){
    return ddc_pending||vop.work||rx.event||shot.result;
}
static void hdmi_resume(void){
    uint64_t now=arm_ticks();
    rk_power_step(&vo_power,now);
    rk_power_step(&vop_power,now);
    if(vo_power.due)return;
    if(waiting_rx){
        waiting_rx=0;
        const char *status=board_hdmi(1);
        if(!rx.attached)rx_status(status);
    }
    if(vop_power.due)return;
    unsigned ready=waiting_tx;
    waiting_tx=0;
    for(unsigned i=0;i<2;i++)
        if((ready&(1u<<i))&&!hdmi[i].masked&&arm_ports[i].present)ddc_plug(i,1);
}
static void hdmi_service(void){
    if(vo_power.due||vop_power.due)hdmi_resume();
    if(hdmi_due)hdmi_dispatch();
    if(ddc_pending||ddc_next)ddc_dispatch();
    if(vop.work||vop.due)vop_service();
    if(rx.event||rx.due||shot.result)rx_dispatch();
}
