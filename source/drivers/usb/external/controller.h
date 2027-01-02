// USB-attached peripheral controller. Each binding owns one independent port.
// The upstream xHCI ring owns copies of packets, never client buffers.
#pragma once
#include "../class.h"
#include "../device/device_control.h"
#include "wire.h"

typedef struct {
    UsbClass usb;
    UsbFunction f;
    uint8_t seq,command,waiting;
    uint8_t request[32],length[32],cancel[32];
    uint16_t frame;
} ExternalUsb;
_Static_assert(sizeof(ExternalUsb)<=4096,"external controller exceeds class page");

static ExternalUsb *xu_owner(UsbDevicePort *p){
    return (ExternalUsb *)((uint8_t *)p - offsetof(ExternalUsb,f));
}
static unsigned xu_send(ExternalUsb *x,unsigned op,unsigned ep,const uint8_t *data,unsigned n){
    if(n>XU_FRAME-XU_BODY)return 0;
    if(!++x->seq)++x->seq;
    uint8_t msg[XU_FRAME]={op,ep,x->seq,n};
    if(n)memcpy(msg+XU_BODY,data,n);
    return usb_class_submit(x->usb.bound,1,n+XU_BODY,1,msg)?x->seq:0;
}
static int xu_command(ExternalUsb *x,unsigned op,const uint8_t *data,unsigned n){
    if(x->waiting)return 0;
    x->command=op;
    x->waiting=xu_send(x,op,0,data,n);
    return !!x->waiting;
}
static int xu_configure(UsbDevicePort *p,const UsbDeviceProfile *profile){
    ExternalUsb *x=xu_owner(p);
    uint16_t need[32]={0};
    if(x->waiting||p->connected||!profile||profile->count!=1||profile->control||
       !usb_requirements(&p->caps,profile,need)||profile->full->size>XU_FRAME-XU_BODY-18)return 0;
    unsigned bytes=usb_arena_bytes(need);
    if(bytes&&(!profile->arena||((uintptr_t)profile->arena&63)||bytes>profile->bytes))return 0;
    // v1 carries one fixed full-speed configuration.
    const uint8_t *cfg=profile->full->data;
    for(unsigned i=9;i<profile->full->size;i+=cfg[i])
        if(cfg[i+1]==4&&cfg[i+3])return 0;
    usb_bind_profile(&x->f,profile,need);
    return 1;
}
static int xu_connect(UsbDevicePort *p,int on){
    ExternalUsb *x=xu_owner(p);
    const UsbDeviceProfile *v=&x->f.profile;
    if(!v->device||!!on==!!p->connected||x->waiting)return 0;
    if(!on)return xu_command(x,XU_DISCONNECT,0,0);
    uint8_t data[XU_FRAME-XU_BODY];
    if(v->full->size>sizeof data-18)return 0;
    memcpy(data,v->device,18);
    memcpy(data+18,v->full->data,v->full->size);
    return xu_command(x,XU_CONNECT,data,18+v->full->size);
}
static const UsbDeviceEndpoint *xu_endpoint(UsbDevicePort *p,unsigned a){
    if(!p->configured||!usb_valid_ep(a))return 0;
    UsbDeviceEndpoint *e=xu_owner(p)->f.ep+usb_slot(a);
    return e->size?e:0;
}
static int xu_offer(UsbDevicePort *p,unsigned a,unsigned n,UsbTransfer *r){
    const UsbDeviceEndpoint *e=xu_endpoint(p,a);
    ExternalUsb *x=xu_owner(p);
    if(!e||x->waiting||x->cancel[usb_slot(a)]||e->busy||e->halted||n>e->payload||
       (r&&(r->queued||!r->done||!r->data)))return 0;
    unsigned i=usb_slot(a);
    uint8_t count=n;
    uint8_t *src=r?r->data:e->data;
    unsigned id=xu_send(x,XU_TRANSFER,a,a&128?src:&count,a&128?n:1);
    if(!id)return 0;
    if(r)usb_queue_append(&x->f.queue[i],r);
    x->f.ep[i].busy=1;x->request[i]=id;x->length[i]=n;
    return 1;
}
static int xu_submit(UsbDevicePort *p,unsigned a,unsigned n){return xu_offer(p,a,n,0);}
static int xu_enqueue(UsbDevicePort *p,unsigned a,UsbTransfer *r){return r&&xu_offer(p,a,r->bytes,r);}
static int xu_cancel(UsbDevicePort *p,unsigned a){
    ExternalUsb *x=xu_owner(p);
    const UsbDeviceEndpoint *e=xu_endpoint(p,a);
    unsigned i=usb_slot(a);
    if(!e||!e->busy||x->cancel[i]||x->waiting)return 0;
    return !!(x->cancel[i]=xu_send(x,XU_CANCEL,a,x->request+i,1));
}
static int xu_halt(UsbDevicePort *p,unsigned a,int on){
    const UsbDeviceEndpoint *e=xu_endpoint(p,a);
    ExternalUsb *x=xu_owner(p);
    uint8_t args[]={a,!!on};
    return e&&!e->busy&&xu_command(x,XU_HALT,args,2);
}
static unsigned xu_frame(UsbDevicePort *p){return xu_owner(p)->frame;}
static void xu_finish(ExternalUsb *x,unsigned i,enum UsbDeviceEvent status,unsigned n){
    UsbFunction *f=&x->f;
    f->ep[i].busy=0;x->request[i]=0;
    if(f->queue[i].head){
        usb_queue_retire(&f->returns,f->queue+i,status,n);
        usb_dispatch(&f->returns);
    }else usb_notify(f,status,usb_address(i),n);
}
static void xu_down(ExternalUsb *x){
    UsbDevicePort *p=&x->f.port;
    p->connected=p->configured=0;
    if(p->generation)usb_device_renew(p);
    for(unsigned i=0;i<32;i++){
        if(x->request[i])xu_finish(x,i,USB_DEV_CANCELLED,0);
        x->cancel[i]=0;
    }
    usb_notify(&x->f,USB_DEV_DETACH,0,0);
}
static int xu_response(ExternalUsb *x,const uint8_t *msg,unsigned size){
    if(!xu_valid(msg,size))return 0;
    UsbFunction *f=&x->f;
    UsbDevicePort *p=&f->port;
    unsigned op=msg[XU_OP],a=msg[XU_EP],id=msg[XU_ID],n=msg[XU_LEN];
    const uint8_t *v=msg+XU_BODY;
    if(op==(XU_TRANSFER|XU_ACK)||op==(XU_CANCEL|XU_ACK)){
        if(!xu_endpoint(p,a))return 0;
        unsigned i=usb_slot(a);
        if(op==(XU_CANCEL|XU_ACK)){
            if(id!=x->cancel[i]||n)return 0;
            x->cancel[i]=0;
            if(x->request[i])xu_finish(x,i,USB_DEV_CANCELLED,0);
            return 1;
        }
        if(id!=x->request[i]||n<2)return 0;
        x->frame=usb_word(v)&2047;v+=2;n-=2;
        if(a&128){
            if(n)return 0;
            n=x->length[i];
        }else{
            if(n>x->length[i])return 0;
            UsbTransfer *r=f->queue[i].head;
            memcpy(r?r->data:f->ep[i].data,v,n);
        }
        xu_finish(x,i,USB_DEV_COMPLETE,n);
        return 1;
    }
    if(id!=x->waiting||a||op!=(x->command|XU_ACK))return 0;
    x->waiting=0;
    switch(x->command){
    case XU_HELLO:
        if(n!=10||memcmp(v,"XUDC",4)||v[4]!=XU_VERSION||!(v[5]&12)||(v[5]&~12)||
           !(usb_word(v+6)|usb_word(v+8))||((v[6]|v[8])&1))return 0;
        *p=(UsbDevicePort){.caps={.in=usb_word(v+6),.out=usb_word(v+8),.types=v[5],
            .max_bytes=XU_PACKET,.max_packets=1,.transactions=1,.max_control=64},
            .configure=xu_configure,.connect=xu_connect,.endpoint=xu_endpoint,.submit=xu_submit,
            .enqueue=xu_enqueue,.cancel=xu_cancel,.halt=xu_halt,.frame=xu_frame};
        return usb_device_register(p);
    case XU_CONNECT:
        if(n!=1||v[0]!=f->profile.full->data[5])return 0;
        f->action=USB_APPLY_CONFIG;f->setup.value=v[0];f->target=f->profile.full->data;
        p->connected=1;usb_select(f);usb_notify(f,USB_DEV_CONFIG,v[0],0);return 1;
    case XU_DISCONNECT:
        if(n)return 0;
        xu_down(x);return 1;
    case XU_HALT:
        if(n!=2||!xu_endpoint(p,v[0])||v[1]>1)return 0;
        f->ep[usb_slot(v[0])].halted=v[1];
        usb_notify(f,USB_DEV_HALT,v[0],v[1]);return 1;
    }
    return 0;
}
static void xu_event(UsbClass *d,unsigned event){
    ExternalUsb *x=d->context;
    UsbBinding *b=d->bound;
    if(event==USB_CLASS_DETACH){
        if(usb_device_unregister(&x->f.port))xu_down(x);
        return;
    }
    if(event==USB_CLASS_ATTACH){
        uint8_t version=XU_VERSION;
        if(!usb_class_owns(b,1)||!usb_class_owns(b,129)||b->endpoint[2].kind!=USB_PIPE_BULK||
           b->endpoint[3].kind!=USB_PIPE_BULK||b->endpoint[2].iface||b->endpoint[3].iface||
           !xu_command(x,XU_HELLO,&version,1))goto fail;
    }else{
        UsbJob *j=b->completed;
        if(j->request.result!=USB_DEV_COMPLETE)goto fail;
        if(j->tag==1){
            if(j->request.actual!=j->request.bytes)goto fail;
            return;
        }
        if(!xu_response(x,j->request.data,j->request.actual))goto fail;
    }
    if(d->bound&&usb_class_submit(b,129,128,2,0))return;
fail:
    usb_class_unregister(d);
}
