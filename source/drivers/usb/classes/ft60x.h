// FT600/FT601 FIFO transport. All calls and callbacks run on the USB owner core.
#pragma once
#include "../class.h"

enum { FT60X_OFFLINE,FT60X_ATTACHED,FT60X_STARTING,FT60X_READY,FT60X_FAILED };
typedef struct Ft60x Ft60x;
typedef struct Ft60xRequest Ft60xRequest;
struct Ft60xRequest {
    void (*done)(Ft60xRequest *,enum UsbDeviceEvent,const uint8_t *,unsigned);
    void *context;
    unsigned bytes,busy;
};
struct Ft60x {
    UsbClass usb;
    Ft60xRequest *request[8]; // Four channels, each with an IN and OUT direction.
    void (*changed)(Ft60x *);
    unsigned state,pipes,initializing,phase;
    uint32_t sequence;
};
static unsigned ft60x_index(unsigned address){return ((address&15)-2)*2+(address>>7);}
static void ft60x_event(UsbClass *,unsigned);
static void ft60x_notify(Ft60x *f,unsigned state){
    f->state=state;
    if(f->changed)f->changed(f);
}
// Wire fields are little endian. Session length excludes this 20-byte command.
static int ft60x_command(Ft60x *f,unsigned address,unsigned op,unsigned bytes,unsigned tag){
    uint8_t p[20]={0};
    uint32_t seq=++f->sequence;
    for(unsigned i=0;i<4;i++){p[i]=seq>>(8*i);p[8+i]=bytes>>(8*i);}
    p[4]=address;p[5]=op;
    return usb_class_submit(f->usb.bound,1,sizeof p,tag,p);
}
static void ft60x_return(Ft60x *f,unsigned index,enum UsbDeviceEvent event,const uint8_t *data,unsigned n){
    Ft60xRequest *r=f->request[index];
    if(!r)return;
    f->request[index]=0;r->busy=0;
    r->done(r,event,data,n);
}
static void ft60x_fail(Ft60x *f){
    // Unregister fences new work. The class engine retains its own DMA buffers
    // until every hardware request retires, even though client requests return.
    f->state=FT60X_FAILED;
    usb_class_unregister(&f->usb);
    if(f->changed)f->changed(f);
}
static unsigned ft60x_pipes(const UsbBinding *b){
    if(b->speed!=3&&b->speed!=4)return 0;
    const uint8_t *control=usb_alt(b->config,0,0),*data=usb_alt(b->config,1,0);
    if(!control||!data||control[5]!=255||data[5]!=255||
       !usb_has(&b->available,0)||!usb_has(&b->available,1)||
       !usb_class_owns(b,1)||!usb_class_owns(b,129))return 0;
    if(b->endpoint[2].kind!=USB_PIPE_BULK||b->endpoint[2].iface||
       b->endpoint[3].kind!=USB_PIPE_INTERRUPT||b->endpoint[3].iface)return 0;
    unsigned mask=0;
    for(unsigned ep=4;ep<12;ep++)if(b->mask&(1u<<ep)){
        if(b->endpoint[ep].kind!=USB_PIPE_BULK||b->endpoint[ep].iface!=1)return 0;
        mask|=1u<<ep;
    }
    return (b->mask&~(mask|12u))?0:mask;
}
// Registration claims interfaces but does not flush FIFOs or send FPGA data.
// Keep f alive through unregister. A changed callback may inspect state only.
static inline int ft60x_register(Ft60x *f,unsigned vendor,unsigned product){
    if(!f||f->usb.bound||f->state==FT60X_STARTING||f->state==FT60X_READY||
       !vendor||vendor>65535||!product||product>65535)return 0;
    f->usb.id=vendor|(product<<16);f->usb.context=f;
    f->usb.event=ft60x_event;f->usb.name="FT60x FIFO";
    return usb_class_register(&f->usb);
}
static inline void ft60x_close(Ft60x *f){
    usb_class_unregister(&f->usb);
    f->state=FT60X_OFFLINE;
}
// Opening explicitly clears stale FIFO sessions. Completion is asynchronous.
static inline int ft60x_open(Ft60x *f){
    if(!f||f->state!=FT60X_ATTACHED||!f->pipes)return 0;
    f->initializing=f->pipes;f->phase=0;f->state=FT60X_STARTING;
    unsigned address=usb_address_from_dci(__builtin_ctz(f->initializing));
    if(ft60x_command(f,address,0,0,0))return 1;
    ft60x_fail(f);return 0;
}
// One request per direction can run concurrently. Writes are copied into the
// USB engine's DMA pool. Read data is borrowed only for the completion callback.
// Larger operations can submit the next chunk from done. Never wait in done.
static inline int ft60x_submit(Ft60x *f,unsigned address,Ft60xRequest *r,const uint8_t *out){
    if(!f||f->state!=FT60X_READY||!usb_valid_ep(address)||(address&15)<2||
       (address&15)>5||!(f->pipes&(1u<<usb_dci(address)))||!r||r->busy||
       !r->done||!r->bytes||r->bytes>USB_JOB_BYTES||(!(address&128)&&!out))return 0;
    unsigned i=ft60x_index(address);
    if(f->request[i])return 0;
    f->request[i]=r;r->busy=1;
    int ok=address&128?ft60x_command(f,address,1,r->bytes,256|address):
        usb_class_submit(f->usb.bound,address,r->bytes,address,out);
    if(!ok){f->request[i]=0;r->busy=0;}
    return ok;
}
static void ft60x_event(UsbClass *d,unsigned event){
    Ft60x *f=d->context;
    if(event==USB_CLASS_DETACH){
        int failed=f->state==FT60X_FAILED;
        f->state=failed?FT60X_FAILED:FT60X_OFFLINE;
        f->pipes=f->initializing=0;
        for(unsigned i=0;i<8;i++)ft60x_return(f,i,failed?USB_DEV_ERROR:USB_DEV_CANCELLED,0,0);
        if(!failed&&f->changed)f->changed(f);
        return;
    }
    UsbBinding *b=d->bound;
    if(event==USB_CLASS_ATTACH){
        f->pipes=ft60x_pipes(b);f->sequence=0;
        if(!f->pipes){ft60x_fail(f);return;}
        ft60x_notify(f,FT60X_ATTACHED);return;
    }
    UsbJob *j=b->completed;
    if(j->request.result!=USB_DEV_COMPLETE||j->request.actual>j->request.bytes||
       (j->address==1&&j->request.actual!=20)){
        ft60x_fail(f);return;
    }
    if(!j->tag){
        unsigned ep=__builtin_ctz(f->initializing);
        if(!f->phase)f->phase=3;
        else{f->initializing&=~(1u<<ep);f->phase=0;}
        if(!f->initializing){ft60x_notify(f,FT60X_READY);return;}
        ep=__builtin_ctz(f->initializing);
        if(!ft60x_command(f,usb_address_from_dci(ep),f->phase,0,0))ft60x_fail(f);
    }else if(j->tag&256){
        unsigned address=j->tag&255;
        Ft60xRequest *r=f->request[ft60x_index(address)];
        if(!r||!usb_class_submit(b,address,r->bytes,address,0))ft60x_fail(f);
    }else{
        unsigned i=ft60x_index(j->address);
        ft60x_return(f,i,USB_DEV_COMPLETE,j->address&128?j->request.data:0,j->request.actual);
    }
}
