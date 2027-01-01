// DesignWare HDMI QP. EDID uses a dedicated SCL/SDA pair on each TX.
// Leave the CEC line, audio selector and video format untouched.
static const RkPins ddc_pins[2]={
    {4,5,2,{{15,5},{16,1}}},{3,5,2,{{22,5},{21,1}}}
};
#include "edid.h"
#include "rk3588_link.h"
static void vop_offer(unsigned i,const GpuTimings *modes);
enum { DDC_ADDR=0xf4,DDC_SEG=0xf8,DDC_DATA=0x10c,
       DDC_STATUS=0x3020,DDC_ENABLE=0x3024,DDC_CLEAR=0x3028,
       DDC_DONE=1,DDC_NACK=4,DDC_IRQ=DDC_DONE|DDC_NACK };
typedef struct {
    uintptr_t base;
    uint64_t due;
    unsigned irq,used,length,video,pins,pcm48;
    uint16_t gate60,gate61;
    volatile unsigned active;
    uint8_t bytes[1024];
    char label[56];
} HdmiDdc;
static HdmiDdc ddc[2];
static volatile unsigned ddc_pending;
static uint64_t ddc_next;

static void ddc_discover(const void *dt,int n,unsigned i,uintptr_t base){
    int vo=fdt_node_offset_by_phandle(dt,prop(dt,n,"rockchip,vo-grf"));
    int io=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-ioc");
    unsigned irq=named_spi(dt,n,"main");
    if(irq!=204+4*i||!rk_domain(dt,n,RK_VO1)||!rk_window(dt,n,0,base,DDC_CLEAR+4)||
       !rk_window(dt,vo,0,0xfd5a8000,0x28)||!rk_window(dt,io,0,0xfd5f0000,0x8094))return;
    const fdt32_t *clk=dt_cells(dt,n,"clocks",12);
    if(!clk||clk[0]!=clk[4]||fdt32_to_cpu(clk[1])!=528+3*i||
       fdt32_to_cpu(clk[5])!=530+3*i||fdt_stringlist_search(dt,n,"clock-names","ref")!=2)return;
    if(!rk_clock_source(clk[0]))return;
    hdptx_discover(dt,n,i);
    ddc[i].pins=rk_pins_declared(dt,n,ddc_pins+i);
    ddc[i].base=base;
    ddc[i].irq=irq;
}
// ACLK_HDCP1_ROOT is the reference for both transmitters. The optional
// HDMITRX_REFSRC parent has a half-step divider before the root divider.
static unsigned ddc_ref_hz(void){
    unsigned root=read32(rk.cru+0x500),sel=(root>>5)&3;
    if(sel==3)return 0;
    uint64_t rate;
    if(sel==2){
        if(!rk_clocks(65,512))return 0;
        unsigned src=read32(rk.cru+0x574),div=3+2*((src>>2)&31);
        rate=(2*rk_pll_hz((src>>7)&1)+div-1)/div;
    }else rate=rk_pll_hz(sel);
    rate/=1+(root&31);
    return rate>=24000000&&rate<=600000000?(unsigned)rate:0;
}
// DDC and the scanout share these gates. Return them after the last user.
static void ddc_release(HdmiDdc *d){
    if(d->video||d->due)return;
    rk_regate(61,d->gate61);
    rk_regate(60,d->gate60);
    d->gate60=d->gate61=0;
}
static int hdmi_clocks(unsigned g60,unsigned g61){
    return rk_powered(RK_VO1)&&rk_clocks(74,5)&&rk_clocks(59,0x1215)&&
        !(read32(rk.cru+0xaec)&0x1a00)&&!(read32(rk.cru+0xaf0)&g60)&&
        !(read32(rk.cru+0xaf4)&g61);
}
static int ddc_ready(unsigned i){
    return rk_pins_ready(ddc_pins+i)&&(read32(0xfd5a800c+i*12)&0xe00)==0xe00&&
           (read32(0xfd5a8024)&(1u<<(10+2*i)));
}
static int ddc_open(HdmiDdc *d,unsigned i){
    uintptr_t b=d->base;
    unsigned g60=i?0:0x800,g61=i?0x84:1;
    if(!hdmi_clocks(g60,g61))return 0;
    int setup=!ddc_ready(i);
    // Never redirect an active transmitter or steal a partial GRF handoff.
    if(setup&&(!d->pins||d->video||(read32(0xfd5a800c+i*12)&0xe00)||
       (read32(0xfd5a8024)&(1u<<(10+2*i)))||!hdptx_available(i)))return 0;
    d->gate60|=rk_ungate(60,g60);
    d->gate61|=rk_ungate(61,g61);
    if(!rk_clocks(60,g60)||!rk_clocks(61,g61)||read32(b+0x3014)||read32(b+DDC_ENABLE)||
       (read32(b+DDC_ADDR)&0x1e)||(read32(b+0x140)&16))goto fail;
    unsigned timer=read32(b+0x80),rate=timer?timer:ddc_ref_hz();
    if(rate<24000000||rate>600000000||!gic_route(d->irq,1))goto fail;
    RkPinChange change={0};
    unsigned grant=1u<<(10+2*i);
    if(setup&&(!rk_pins_apply(&change,ddc_pins+i)||
       !rk_field(&change,0xfd5a800c+i*12,0xe00,0xe00)||
       !rk_field(&change,0xfd5a8024,grant,grant)))goto undo;
    if(!timer){
        write32(b+0x80,rate);
        if(read32(b+0x80)!=rate)goto undo;
        write32(b+0xec,1);
        write32(b+0xe4,0x085c085c);
    }
    return 1;
undo:
    rk_pins_undo(&change);
    gic_route(d->irq,0);
fail:
    ddc_release(d);
    return 0;
}
static void ddc_deadline(void){
    uint64_t a=ddc[0].due,b=ddc[1].due;
    ddc_next=a&&(!b||a<b)?a:b;
}
static void ddc_request(HdmiDdc *d){
    unsigned n=d->used;
    // E-DDC uses 256-byte segments. The extended command sends the
    // segment pointer before the normal 0x50 offset and byte read.
    if(n>=256)write32(d->base+DDC_SEG,0x30|((n>>8)<<7));
    unsigned addr=(0x50<<5)|((n&255)<<12);
    write32(d->base+DDC_ADDR,addr);
    write32(d->base+DDC_ADDR,addr|(n<256?4:16));
}
static void ddc_stop(HdmiDdc *d){
    write32(d->base+DDC_ENABLE,0);
    d->active=0;
    __atomic_fetch_and(&ddc_pending,~(1u<<(d-ddc)),__ATOMIC_RELAXED);
    write32(d->base+DDC_ADDR,0);
    if(d->used!=d->length)write32(d->base+0xec,1);
    write32(d->base+DDC_CLEAR,DDC_IRQ);
    gic_route(d->irq,0);
    d->due=0;
    ddc_release(d);
    ddc_deadline();
}
static void ddc_plug(unsigned i,unsigned up){
    HdmiDdc *d=ddc+i;
    uintptr_t b=d->base;
    if(!b)return;
    if(d->due)ddc_stop(d);
    if(!up||!ddc_open(d,i))return;
    d->used=0;
    d->length=128;
    d->due=arm_ticks()+hz;
    ddc_deadline();
    write32(b+DDC_CLEAR,DDC_IRQ);
    d->active=1;
    write32(b+DDC_ENABLE,DDC_IRQ);
    ddc_request(d);
}
// One byte per completion. Decoding and UI notification stay in foreground.
static int ddc_irq(unsigned id){
    if(id!=204&&id!=208)return 0;
    unsigned i=id==208;
    HdmiDdc *d=ddc+i;
    if(!d->active)return 0;
    unsigned flags=read32(d->base+DDC_STATUS)&DDC_IRQ;
    if(!flags)return 0;
    write32(d->base+DDC_CLEAR,flags);
    if(flags==DDC_DONE&&!hdmi[i].masked){
        d->bytes[d->used++]=read32(d->base+DDC_DATA);
        if(d->used==128)d->length=128u*(1+d->bytes[126]);
        if(d->used<d->length&&d->length<=sizeof d->bytes){
            ddc_request(d);
            return 1;
        }
    }
    write32(d->base+DDC_ENABLE,0);
    d->active=0;
    __atomic_fetch_or(&ddc_pending,1u<<i,__ATOMIC_RELEASE);
    return 1;
}
static void ddc_publish(unsigned i,HdmiDdc *d){
    GpuTimings modes;
    char name[32];unsigned rate;
    if(!edid_parse(&modes,d->bytes,d->used,0,0,name,&rate)||(!*name&&!modes.count))return;
    memcpy(d->label,"HDMI OUT 0",11);
    d->label[9]+=(char)i;
    char *p=d->label+10;
    if(*name){
        *p++=' ';
        unsigned j=0;
        for(;j+1<sizeof arm_ports[i].model&&name[j];j++)
            *p++=arm_ports[i].model[j]=name[j];
        arm_ports[i].model[j]=0;
    }
    d->pcm48=modes.pcm48;
    arm_ports[i].sink=gpu_sink_key(d->bytes);
    arm_port_revision++;
    if(modes.count){
        vop_offer(i,&modes);
        memcpy(p," EDID ",6);
        p=hdmi_number(p+6,modes.mode[0].width);
        *p++='x';
        p=hdmi_number(p,modes.mode[0].height);
    }
    *p=0;
    arm_device[hdmi[i].index].name=d->label;
    arm_display_changed();
}
static void ddc_dispatch(void){
    if(!ddc_pending&&arm_ticks()<ddc_next)return;
    unsigned done=__atomic_exchange_n(&ddc_pending,0,__ATOMIC_ACQUIRE);
    for(unsigned i=0;i<2;i++){
        HdmiDdc *d=ddc+i;
        if(!d->due||(!(done&(1u<<i))&&arm_ticks()<d->due))continue;
        if(!hdmi[i].masked&&d->used==d->length)ddc_publish(i,d);
        ddc_stop(d);
    }
}
