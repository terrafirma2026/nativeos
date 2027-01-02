// One USB function on the ARM board's dual-role DWC3. The shared engine
// owns descriptors and queues. Only this backend sees physical endpoints.
#pragma once
#include "../device/device_control.h"
#include "core/dma.h"

enum {
    D3_EVENT=0xc400,D3_SIZE=0xc408,D3_COUNT=0xc40c,
    D3_CFG=0xc700,D3_CTL=0xc704,D3_EVENTS=0xc708,D3_STATUS=0xc70c,D3_ENABLE=0xc720,
    D3_EP=0xc800,D3_RUN=1u<<31,D3_RESET=1u<<30,D3_HALTED=1u<<22,
    D3_CONFIG=1,D3_RESOURCE=2,D3_STALL=4,D3_CLEAR=5,D3_START=6,D3_UPDATE=7,D3_END=8,D3_NEW=9,
    D3_IOC=256,D3_ACTIVE=1024,D3_FORCE=2048,D3_RING=1024,
    D3_IDLE=0,D3_RESETTING,D3_BOOT,D3_LIVE,D3_STOPPING,D3_FAULT,
    D3_SETUP=2,D3_STATUS2,D3_STATUS3,D3_DATA,D3_WAIT,D3_REJECT
};
typedef struct {uint32_t lo,hi,size,control;} D3Trb;
typedef struct {
    volatile uint32_t events[D3_RING/4];
    volatile D3Trb trb[33]; // spare for a terminating EP0 IN zero packet
    _Alignas(64) uint8_t control[2048];
} D3Page;
_Static_assert(sizeof(D3Page)<=4096,"DWC3 DMA page");
// One optional DMA page covers every direction. Six queued service
// intervals and one hardware link per direction, plus software cursors.
enum { D3_DEPTH=6 };
typedef struct {
    volatile D3Trb trb[D3_DEPTH+1];
    UsbTransfer *tail;
    uint16_t frame;
    uint8_t head,used,token;
} D3Stream;
_Static_assert(sizeof(D3Stream)*32<=4096,"DWC3 periodic rings");
static UsbFunction d3f;
static struct D3Controller {
    D3Page *page;
    D3Stream *stream;
    unsigned drain,errors;
    uint64_t due,sleep;
    volatile unsigned irq;
    unsigned phase,head,boot,cmd,phys,stage,dir,length,status;
    unsigned active,ready,stop,changing,opening,resources,stall,halt,enabled;
    unsigned allocating,applying,zlp,reset,modify,setup_pending,mps;
    unsigned direct[32];
    uint8_t index[32],routed,failed,kick;
} d3;
// Session lifetime exceeds a controller reset. Only explicitly persistent
// profiles can keep their arena and callback context between connections.
static struct {uint8_t armed,rise,cancel;} session;
static unsigned d3_read(unsigned r){return read32(d3_port.base+r);}
static void d3_write(unsigned r,unsigned v){write32(d3_port.base+r,v);}
static unsigned d3_phys(unsigned i){return usb_dci(usb_address(i));}
static unsigned d3_slot(unsigned n){return usb_slot(usb_address_from_dci(n));}
static unsigned d3_frame(UsbDevicePort *self __attribute__((unused))){return d3_read(D3_STATUS)>>((d3f.port.high||d3f.port.super)?6:3)&2047;}
static const UsbDeviceEndpoint *d3_endpoint(UsbDevicePort *self __attribute__((unused)),unsigned a){
    unsigned i=usb_slot(a);
    if(d3.phase!=D3_LIVE||!usb_valid_ep(a)||!(d3.active&(1u<<i)))return 0;
    return &d3f.ep[i];
}
static int d3_overlap(const void *p,unsigned bytes,const void *page){
    uintptr_t a=(uintptr_t)p,b=(uintptr_t)page;
    return a<b?bytes>b-a:a-b<4096;
}
static int d3_buffer(const void *p,unsigned bytes){
    return p&&!((uintptr_t)p&63)&&arm_dma_window(p,bytes)&&
        !d3_overlap(p,bytes,d3.page)&&(!d3.stream||!d3_overlap(p,bytes,d3.stream));
}
static int d3_configure(UsbDevicePort *self __attribute__((unused)),const UsbDeviceProfile *p){
    uint16_t need[32]={0};
    if(d3.phase!=D3_IDLE||session.armed||d3f.returns.first)return 0;
    unsigned types=usb_requirements(&d3f.port.caps,p,need);
    if(!types)return 0;
    for(unsigned i=0;i<p->count;i++)
        if(p->full[i].size>sizeof d3.page->control||p->high[i].size>sizeof d3.page->control||
           (d3f.port.caps.super_speed&&p->super&&p->super[i].size>sizeof d3.page->control))return 0;
    unsigned bytes=usb_arena_bytes(need);
    if(bytes&&(bytes>p->bytes||!d3_buffer(p->arena,p->bytes)))return 0;
    if(types&(1u<<USB_PIPE_ISO)){
        if(!d3.stream){
            D3Stream *rings=arm_dma_pages(d3_port.slot,1);
            if(!rings)return 0;
            if(d3_overlap(p->arena,p->bytes,rings)){arm_dma_free(rings);return 0;}
            d3.stream=rings;
        }
    }else if(d3.stream){
        arm_dma_free(d3.stream);d3.stream=NULL;
    }
    usb_bind_profile(&d3f,p,need);
    return 1;
}
static int d3_offer(unsigned a,UsbTransfer *r,unsigned bytes){
    unsigned i=usb_slot(a),bit=1u<<i;
    const UsbDeviceEndpoint *ep=d3_endpoint(&d3f.port,a);
    if(!ep||d3f.port.suspended||((d3.stop|d3.changing|d3.stall)&bit))return 0;
    if(i>=16&&ep->type==USB_PIPE_ISO&&bytes!=usb_device_capacity(ep,a))return 0;
    if(!usb_device_accept(&d3f,i,r,bytes))return 0;
    if(!r)d3.direct[i]=bytes;
    if(!d3f.ep[i].busy||d3f.ep[i].type==USB_PIPE_ISO){
        d3f.ep[i].busy=1;
        d3.ready|=bit;d3.kick=1;
    }
    return 1;
}
static int d3_submit(UsbDevicePort *self __attribute__((unused)),unsigned a,unsigned bytes){return d3_offer(a,0,bytes);}
static int d3_enqueue(UsbDevicePort *self __attribute__((unused)),unsigned a,UsbTransfer *r){
    return r&&d3_buffer(r->data,r->bytes?r->bytes:1)&&d3_offer(a,r,r->bytes);
}
static int d3_cancel(UsbDevicePort *self __attribute__((unused)),unsigned a){
    const UsbDeviceEndpoint *ep=d3_endpoint(&d3f.port,a);
    unsigned bit=1u<<usb_slot(a);
    if(!ep||!ep->busy||(d3.stop&bit))return 0;
    d3.stop|=bit;d3.kick=1;
    return 1;
}
static int d3_halt(UsbDevicePort *self __attribute__((unused)),unsigned a,int on){
    const UsbDeviceEndpoint *ep=d3_endpoint(&d3f.port,a);
    unsigned bit=1u<<usb_slot(a);
    if(!ep||ep->busy||ep->type==USB_PIPE_ISO||((d3.changing|d3.stall)&bit))return 0;
    d3.stall|=bit;
    if(on)d3.halt|=bit;
    else d3.halt&=~bit;
    d3.kick=1;
    return 1;
}
static void d3_retire(unsigned i,enum UsbDeviceEvent result,unsigned bytes){
    UsbQueue *q=&d3f.queue[i];
    unsigned bit=1u<<i;
    d3.ready&=~bit;d3.stop&=~bit;
    if(!d3f.ep[i].busy)return;
    d3f.ep[i].busy=0;
    if(!q->head){usb_notify(&d3f,result,usb_address(i),bytes);return;}
    usb_queue_retire(&d3f.returns,q,result,bytes);
    if(q->head){d3f.ep[i].busy=1;d3.ready|=bit;}
}
static void d3_stop(int fault){
    d3.phase=D3_STOPPING;d3.failed=fault;d3.kick=0;
    gic_route(d3_port.irq,0);d3.routed=0;d3.irq=0;
    d3_write(D3_SIZE,D3_RING|(1u<<31));
    d3_write(D3_EVENTS,0);
    d3_write(D3_CTL,d3_read(D3_CTL)&~D3_RUN);
    d3.due=arm_ticks()+hz/100;
}
static void d3_unplug(void){
    if(d3.phase==D3_RESETTING)session.cancel=1;
    else if(d3.phase==D3_BOOT||d3.phase==D3_LIVE)d3_stop(0);
}
static int d3_begin(void){
    if((d3_read(0xc110)&0x3800)!=0x2000||!(d3_read(D3_STATUS)&D3_HALTED)||
       (d3_read(D3_CTL)&(D3_RUN|D3_RESET))||(d3_read(D3_SIZE)&65535)||
       d3_read(D3_COUNT)||d3_read(D3_ENABLE)||!gic_route(d3_port.irq,1))return 0;
    d3.routed=1;d3.phase=D3_RESETTING;
    d3_write(D3_CTL,D3_RESET);
    d3.due=arm_ticks()+hz/50;
    return 1;
}
static int d3_connect(UsbDevicePort *self __attribute__((unused)),int on){
    if(!on){
        if(!session.armed&&d3.phase!=D3_LIVE)return 0;
        session.armed=session.rise=0;
        d3_unplug();
        return 1;
    }
    if(d3.phase!=D3_IDLE||session.armed||!d3f.profile.device||d3f.returns.first)return 0;
    if(d3_vbus_pending())d3_vbus_take();
    if(d3_session()){
        if(!d3_begin())return 0;
    }else if(!d3f.profile.reconnect)return 0;
    session.armed=d3f.profile.reconnect;
    return 1;
}
static void d3_detach(void){
    d3.due=0;
    d3f.port.connected=0;
    int halted=(d3_read(D3_STATUS)&D3_HALTED)&&!(d3_read(D3_CTL)&D3_RESET);
    if(d3.failed||!halted){
        d3.phase=D3_FAULT;
        session.armed=session.rise=0;
        d3_unwatch();
        usb_device_unregister(&d3f.port);
        arm_device[d3_port.slot].driver=NULL;
        usb_notify(&d3f,USB_DEV_ERROR,0,0);
    }
    // Never release a request while a bus master could still write to it.
    if(!halted)return;
    dma_acquire();
    d3_write(D3_ENABLE,0);d3_write(D3_SIZE,0);
    d3_write(D3_COUNT,d3_read(D3_COUNT)&0xfffc);
    d3_write(D3_EVENT,0);d3_write(D3_EVENT+4,0);
    for(unsigned i=1;i<32;i++)d3_retire(i,USB_DEV_CANCELLED,0);
    d3f.port.address=d3f.port.configured=d3f.port.suspended=d3f.port.wakeup=d3f.port.high=0;
    d3f.port.super=0;d3f.port.isoch_delay=0;memset(d3f.port.sel,0,sizeof d3f.port.sel);
    d3f.config=NULL;
    d3f.action=d3f.test=0;
    d3=(struct D3Controller){.phase=d3.phase==D3_FAULT?D3_FAULT:D3_IDLE,.page=d3.page,.stream=d3.stream};
    usb_notify(&d3f,USB_DEV_DETACH,0,0);
}
static int d3_wake(UsbDevicePort *self __attribute__((unused))){
    if(d3.phase!=D3_LIVE||d3f.port.super||!usb_can_resume(&d3f.port,arm_ticks()-d3.sleep,hz)||!d3_session())return 0;
    unsigned status=d3_read(D3_STATUS),ctl=d3_read(D3_CTL),events=d3_read(D3_EVENTS);
    // Only a suspended USB2 link may request recovery. The controller
    // times the signal. Link-change IRQ stays enabled until U0 or reset.
    if((status&(1u<<29))||((status>>18)&15)!=3||(ctl&(15u<<5))||(events&8))return 0;
    d3_write(D3_EVENTS,events|8);
    d3_write(D3_CTL,ctl|(8u<<5));
    return 1;
}
static void d3_attach(void){
    if(!d3_port.base||d3.page)return;
    d3.page=arm_dma_pages(d3_port.slot,1);
    if(!d3.page)return;
    d3.phase=D3_IDLE;
    int watch=d3_watch();
    if(!watch&&!d3_session())goto release;
    d3f.port=(UsbDevicePort){
        .caps={.in=(1u<<d3_port.in)-2,.out=(1u<<d3_port.out)-2,.tx_fifos=d3_port.in-1,
               .high_speed=1,.super_speed=d3_port.super,.reconnect=watch,.remote_wake=1,.transactions=1,.max_control=sizeof d3.page->control,
               .iso_transactions=3,.iso_interval=14,.max_bytes=0xffffff,.max_packets=0x1fffff,
               .types=(1<<USB_PIPE_BULK)|(1<<USB_PIPE_INTERRUPT)|(1<<USB_PIPE_ISO)},
        .configure=d3_configure,.connect=d3_connect,.endpoint=d3_endpoint,
        .submit=d3_submit,.enqueue=d3_enqueue,.cancel=d3_cancel,.halt=d3_halt,.frame=d3_frame,.wake=d3_wake};
    if(!usb_device_register(&d3f.port))goto release;
    arm_device[d3_port.slot].driver="DWC3 device";
    usb_identity_start(&d3f,d3_port.vid,d3_port.pid);
    return;
release:
    d3_unwatch();
    arm_dma_free(d3.page);
    d3.page=NULL;
}
#include "commands.h"
#include "iso.h"
#include "control.h"
#include "events.h"
