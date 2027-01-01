// RK3588 DesignWare HDMI QP. Use the firmware's live DDC pins and timebase.
// No PHY, clock, video timing, audio or hot-plug registers are programmed here.
#include "edid.h"
enum { DDC_ADDR=0xf4,DDC_SEG=0xf8,DDC_DATA=0x10c,
       DDC_STATUS=0x3020,DDC_ENABLE=0x3024,DDC_CLEAR=0x3028,
       DDC_DONE=1,DDC_NACK=4,DDC_IRQ=DDC_DONE|DDC_NACK };
typedef struct {
    uintptr_t base;
    uint64_t due;
    unsigned irq,used,length;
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
    if(irq!=204+4*i||!rk_window(dt,n,0,base,DDC_CLEAR+4)||
       !rk_window(dt,vo,0,0xfd5a8000,0x28)||!rk_window(dt,io,0,0xfd5f0000,0x8094))return;
    ddc[i].base=base;
    ddc[i].irq=irq;
}
static int ddc_ready(unsigned i){
    unsigned g60=i?0:0x800,g61=i?0x84:1;
    if(!rk_powered(1u<<18,1u<<16)||!rk_clocks(74,5)||!rk_clocks(59,0x1215)||
       !rk_clocks(60,g60)||!rk_clocks(61,g61)||(read32(rk.cru+0xaec)&0x1a00)||
       (read32(rk.cru+0xaf0)&g60)||(read32(rk.cru+0xaf4)&g61))return 0;
    // TX0 GPIO4_B7/C0 and TX1 GPIO3_C6/C5 must be muxed to HDMI.
    if(i?(read32(0xfd5f8074)&0xff0)!=0x550:
       (read32(0xfd5f808c)&0xf000)!=0x5000||(read32(0xfd5f8090)&15)!=5)return 0;
    return (read32(0xfd5a800c+i*12)&0xe00)==0xe00&&
           (read32(0xfd5a8024)&(1u<<(10+2*i)));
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
    d->due=0;
    ddc_deadline();
}
static void ddc_plug(unsigned i,unsigned up){
    HdmiDdc *d=ddc+i;
    uintptr_t b=d->base;
    if(!b)return;
    if(d->due)ddc_stop(d);
    if(!up||!ddc_ready(i))return;
    unsigned ref=read32(b+0x80);
    if(ref<24000000||ref>600000000||read32(b+0x3014)||read32(b+DDC_ENABLE)||
       (read32(b+DDC_ADDR)&0x1e)||!gic_route(d->irq,1))return;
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
    arm_ports[i].sink=gpu_sink_key(d->bytes);
    arm_port_revision++;
    if(modes.count){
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
        ddc_stop(d);
        if(!hdmi[i].masked&&d->used==d->length)ddc_publish(i,d);
    }
}
