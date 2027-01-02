// USB-attached peripheral controller. Each binding owns one independent port.
// The upstream xHCI ring owns copies of packets, never client buffers.
#pragma once
#include "../class.h"
#include "../device/device_control.h"
#include "wire.h"

typedef struct {
    UsbClass usb;
    UsbFunction f;
    uint8_t seq,command,waiting,setup;
    uint8_t request[32],length[32],cancel[32];
    uint16_t frame;
} ExternalUsb;
_Static_assert(sizeof(ExternalUsb)<=4096,"external controller exceeds class page");

static ExternalUsb *xu_owner(UsbDevicePort *p){
    return (ExternalUsb *)((uint8_t *)p - offsetof(ExternalUsb,f));
}
static unsigned xu_send(ExternalUsb *x,unsigned op,unsigned ep,const uint8_t *data,unsigned n){
    unsigned prefix=op==XU_CONNECT?18:0;
    if(n>XU_FRAME-XU_BODY-prefix)return 0;
    UsbJob *j=usb_class_prepare(x->usb.bound,1,XU_BODY+prefix+n,1);
    if(!j)return 0;
    if(!++x->seq)++x->seq;
    uint8_t *msg=j->request.data;
    msg[XU_OP]=op;msg[XU_EP]=ep;msg[XU_ID]=x->seq;msg[XU_LEN]=prefix+n;
    if(prefix)memcpy(msg+XU_BODY,x->f.profile.device,18);
    if(n)memcpy(msg+XU_BODY+prefix,data,n);
    return usb_class_commit(j)?x->seq:0;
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
    if(x->waiting||p->connected||!profile||profile->count!=1||!usb_requirements(&p->caps,profile,need)||
       (profile->control&&!p->reply))return 0;
    usb_bind_profile(&x->f,profile,need);
    return 1;
}
static int xu_connect(UsbDevicePort *p,int on){
    ExternalUsb *x=xu_owner(p);
    const UsbDeviceProfile *v=&x->f.profile;
    if(!v->device||!!on==!!p->connected)return 0;
    if(!on)return xu_command(x,XU_DISCONNECT,0,0);
    return xu_command(x,XU_CONNECT,v->full->data,v->full->size);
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
    return e&&e->type!=USB_PIPE_ISO&&!e->busy&&xu_command(x,XU_HALT,args,2);
}
static unsigned xu_frame(UsbDevicePort *p){return xu_owner(p)->frame;}
static void xu_finish(ExternalUsb *x,unsigned i,enum UsbDeviceEvent status,unsigned n){
    x->request[i]=0;
    usb_device_retire(&x->f,i,status,n);
    usb_dispatch(&x->f.returns);
}
static void xu_down(ExternalUsb *x){
    UsbDevicePort *p=&x->f.port;
    x->setup=0;
    p->connected=p->configured=0;
    for(unsigned i=0;i<32;i++){
        if(x->request[i])xu_finish(x,i,USB_DEV_CANCELLED,0);
        x->cancel[i]=0;
    }
    usb_notify(&x->f,USB_DEV_DETACH,0,0);
}
// A peer SETUP carries eight wire bytes followed by the OUT stage, if any.
// Echo its cookie in the reply's endpoint field, independent of data tags.
static void xu_reply(UsbDevicePort *p,const uint8_t *data,int n){
    ExternalUsb *x=xu_owner(p);
    unsigned id=x->setup;
    if(!id)return;
    x->setup=0;
    if(!xu_send(x,n<0?XU_STALL:XU_REPLY,id,data,n<0?0:n))
        usb_class_unregister(&x->usb);
}
static int xu_setup(ExternalUsb *x,unsigned id,uint8_t *v,unsigned n){
    UsbFunction *f=&x->f;
    if(!f->port.reply||n<8||(!f->port.connected&&!(x->waiting&&x->command==XU_CONNECT)))return 0;
    x->setup=id;
    int out=usb_decode_setup(f,v);
    UsbSetup *q=&f->setup;
    // The posted 128-byte receive slot has room after the frame and SETUP.
    // The callback either consumes OUT here or fills this space for IN.
    uint8_t *data=v+8;
    int result=-1;
    unsigned cap=q->length>XU_PACKET?XU_PACKET:q->length;
    if((unsigned)out<=XU_PACKET&&n==8u+out&&f->profile.control&&
       ((q->type&96)==32||(q->type&96)==64||((q->type&128)&&q->request==6&&!(q->type&96)))){
        result=f->profile.control(f->profile.context,q,data,cap);
        if(result==USB_CONTROL_DEFER)return 1;
        if((unsigned)result>cap||(!(q->type&128)&&result))result=-1;
    }
    xu_reply(&f->port,data,result);
    return 1;
}
// The peer holds SET_INTERFACE status until both sides agree. It must
// quiesce the old alternate first. No isochronous transfer is retried.
static int xu_alternate(ExternalUsb *x,unsigned id,const uint8_t *v,unsigned n){
    UsbFunction *f=&x->f;
    if(n!=2||f->port.caps.fixed_config||!f->port.configured)return 0;
    x->setup=0;
    f->port.setup_id++;
    unsigned iface=v[0],alt=v[1];
    const uint8_t *next=usb_alt(f->config,iface,alt);
    if(!next||x->waiting)return !!xu_send(x,XU_STALL,id,NULL,0);
    unsigned mask=f->endpoints[iface];
    for(unsigned m=mask;m;m&=m-1){
        unsigned i=__builtin_ctz(m);
        if(x->request[i]||x->cancel[i])return !!xu_send(x,XU_STALL,id,NULL,0);
    }
    if(!xu_send(x,XU_REPLY,id,NULL,0))return 0;
    for(unsigned m=mask;m;m&=m-1){
        unsigned i=__builtin_ctz(m);
        f->ep[i]=(UsbDeviceEndpoint){.data=f->ep[i].data};
    }
    f->action=USB_APPLY_ALT;f->target=next;
    usb_select(f);
    usb_notify(f,USB_DEV_INTERFACE,iface,alt);
    return 1;
}
static int xu_response(ExternalUsb *x,uint8_t *msg,unsigned size){
    if(!xu_valid(msg,size))return 0;
    UsbFunction *f=&x->f;
    UsbDevicePort *p=&f->port;
    unsigned op=msg[XU_OP],a=msg[XU_EP],id=msg[XU_ID],n=msg[XU_LEN];
    uint8_t *v=msg+XU_BODY;
    if(op==XU_SETUP)return !a&&xu_setup(x,id,v,n);
    if(op==XU_ALT)return !a&&xu_alternate(x,id,v,n);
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
        // Once CANCEL is queued, its ACK or detach owns the sole return.
        // A crossing transfer ACK must never start the next relay leg.
        if(x->cancel[i])return 1;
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
    case XU_HELLO:{
        unsigned flags=n==11?v[10]:0;
        unsigned types=12|((flags&XU_CAP_ALT)?1u<<USB_PIPE_ISO:0);
        if((n!=10&&n!=11)||memcmp(v,"XUDC",4)||v[4]!=XU_VERSION||!(v[5]&types)||(v[5]&~types)||
           !(usb_word(v+6)|usb_word(v+8))||((v[6]|v[8])&1))return 0;
        *p=(UsbDevicePort){.caps={.in=usb_word(v+6),.out=usb_word(v+8),.types=v[5],
            .max_bytes=XU_PACKET,.max_packets=1,.transactions=1,.max_control=64,
            .fixed_config=!(flags&XU_CAP_ALT),.max_config=XU_FRAME-XU_BODY-18},
            .reply=flags&XU_CAP_CONTROL?xu_reply:NULL,
            .configure=xu_configure,.connect=xu_connect,.endpoint=xu_endpoint,.submit=xu_submit,
            .enqueue=xu_enqueue,.cancel=xu_cancel,.halt=xu_halt,.frame=xu_frame};
        return usb_device_register(p);
    }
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
