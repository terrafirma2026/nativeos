// One USB2 function on the ARM board's dual-role DWC3. The shared engine
// owns descriptors and queues. Only this backend sees physical endpoints.
#pragma once
#include "../device/device_control.h"
#include "core/dma.h"

enum {
    D3_EVENT=0xc400,D3_SIZE=0xc408,D3_COUNT=0xc40c,
    D3_CFG=0xc700,D3_CTL=0xc704,D3_EVENTS=0xc708,D3_STATUS=0xc70c,D3_ENABLE=0xc720,
    D3_EP=0xc800,D3_RUN=1u<<31,D3_RESET=1u<<30,D3_HALTED=1u<<22,
    D3_CONFIG=1,D3_RESOURCE=2,D3_STALL=4,D3_CLEAR=5,D3_START=6,D3_END=8,D3_NEW=9,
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
static UsbFunction d3f;
static struct D3Controller {
    D3Page *page;
    uint64_t due;
    volatile unsigned irq;
    unsigned phase,head,boot,cmd,phys,stage,dir,length,status;
    unsigned active,ready,stop,changing,opening,resources,stall,halt,enabled;
    unsigned allocating,applying,zlp,reset;
    unsigned direct[32];
    uint8_t index[32],routed,failed,kick;
} d3;
static unsigned d3_read(unsigned r){return read32(d3_port.base+r);}
static void d3_write(unsigned r,unsigned v){write32(d3_port.base+r,v);}
static unsigned d3_phys(unsigned i){return usb_dci(usb_address(i));}
static unsigned d3_slot(unsigned n){return usb_slot(usb_address_from_dci(n));}
static unsigned d3_frame(void){return d3_read(D3_STATUS)>>(d3f.port.high?6:3)&2047;}
static const UsbDeviceEndpoint *d3_endpoint(unsigned a){
    unsigned i=usb_slot(a);
    if(d3.phase!=D3_LIVE||!usb_valid_ep(a)||!(d3.active&(1u<<i)))return 0;
    return &d3f.ep[i];
}
static int d3_buffer(const void *p,unsigned bytes){
    uintptr_t a=(uintptr_t)p,b=(uintptr_t)d3.page;
    return p&&!(a&63)&&arm_dma_window(p,bytes)&&(a>=b+4096||(a<b&&bytes<=b-a));
}
static int d3_configure(const UsbDeviceProfile *p){
    uint16_t need[32]={0};
    if(d3.phase!=D3_IDLE||d3f.returns.first||!usb_requirements(&d3f.port.caps,p,need))return 0;
    for(unsigned i=0;i<p->count;i++)
        if(p->full[i].size>sizeof d3.page->control||p->high[i].size>sizeof d3.page->control)return 0;
    unsigned bytes=usb_arena_bytes(need);
    if(bytes&&(bytes>p->bytes||!d3_buffer(p->arena,p->bytes)))return 0;
    usb_bind_profile(&d3f,p,need);
    return 1;
}
static int d3_offer(unsigned a,UsbTransfer *r,unsigned bytes){
    unsigned i=usb_slot(a),bit=1u<<i;
    if(!d3_endpoint(a)||d3f.port.suspended||((d3.stop|d3.changing|d3.stall)&bit)||
       !usb_device_accept(&d3f,i,r,bytes))return 0;
    if(!r)d3.direct[i]=bytes;
    if(!d3f.ep[i].busy){
        d3f.ep[i].busy=1;
        d3.ready|=bit;d3.kick=1;
    }
    return 1;
}
static int d3_submit(unsigned a,unsigned bytes){return d3_offer(a,0,bytes);}
static int d3_enqueue(unsigned a,UsbTransfer *r){
    return r&&d3_buffer(r->data,r->bytes?r->bytes:1)&&d3_offer(a,r,r->bytes);
}
static int d3_cancel(unsigned a){
    const UsbDeviceEndpoint *ep=d3_endpoint(a);
    unsigned bit=1u<<usb_slot(a);
    if(!ep||!ep->busy||(d3.stop&bit))return 0;
    d3.stop|=bit;d3.kick=1;
    return 1;
}
static int d3_halt(unsigned a,int on){
    const UsbDeviceEndpoint *ep=d3_endpoint(a);
    unsigned bit=1u<<usb_slot(a);
    if(!ep||ep->busy||((d3.changing|d3.stall)&bit))return 0;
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
static int d3_connect(int on){
    if(!on){
        if(d3.phase!=D3_LIVE)return 0;
        d3_stop(0);return 1;
    }
    if(d3.phase!=D3_IDLE||!d3f.profile.device||d3f.returns.first||!d3_session()||
       (d3_read(0xc110)&0x3800)!=0x2000||!(d3_read(D3_STATUS)&D3_HALTED)||
       (d3_read(D3_CTL)&(D3_RUN|D3_RESET))||(d3_read(D3_SIZE)&65535)||
       d3_read(D3_COUNT)||d3_read(D3_ENABLE)||!gic_route(d3_port.irq,1))return 0;
    d3.routed=1;d3.phase=D3_RESETTING;
    d3_write(D3_CTL,D3_RESET);
    d3.due=arm_ticks()+hz/50;
    return 1;
}
static void d3_detach(void){
    d3.due=0;
    d3f.port.connected=0;
    int halted=(d3_read(D3_STATUS)&D3_HALTED)&&!(d3_read(D3_CTL)&D3_RESET);
    if(d3.failed||!halted){
        d3.phase=D3_FAULT;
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
    d3f.config=NULL;
    d3f.action=d3f.test=0;
    d3=(struct D3Controller){.phase=d3.phase==D3_FAULT?D3_FAULT:D3_IDLE,.page=d3.page};
    usb_notify(&d3f,USB_DEV_DETACH,0,0);
}
static void d3_attach(void){
    if(!d3_port.base||d3.page)return;
    d3.page=arm_dma_pages(d3_port.slot,1);
    if(!d3.page)return;
    d3.phase=D3_IDLE;
    d3f.port=(UsbDevicePort){
        .caps={.in=(1u<<d3_port.in)-2,.out=(1u<<d3_port.out)-2,.tx_fifos=d3_port.in-1,
               .high_speed=1,.transactions=1,.max_control=sizeof d3.page->control,
               .types=(1<<USB_PIPE_BULK)|(1<<USB_PIPE_INTERRUPT),.max_bytes=0xffffff,.max_packets=0x1fffff},
        .configure=d3_configure,.connect=d3_connect,.endpoint=d3_endpoint,
        .submit=d3_submit,.enqueue=d3_enqueue,.cancel=d3_cancel,.halt=d3_halt,.frame=d3_frame};
    if(usb_device_register(&d3f.port))arm_device[d3_port.slot].driver="DWC3 device";
    else{arm_dma_free(d3.page);d3.page=NULL;}
}
#include "commands.h"
#include "control.h"
#include "events.h"
