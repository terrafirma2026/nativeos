// One selected host class and one configured peripheral port. The app owns
// the endpoint map and all route storage until usb_routes_idle() is true.
#pragma once
#include "class.h"
#include "device/relay.h"

typedef struct UsbRoutes UsbRoutes;
typedef struct {
    UsbRelay relay;
    UsbRoutes *group;
    uint8_t source,target;
} UsbRoute;
struct UsbRoutes {
    UsbClass *source;
    UsbRoute *routes;
    unsigned count,draining;
    void (*complete)(UsbRoute *,unsigned);
    enum UsbDeviceEvent result;
};
static inline int usb_routes_idle(const UsbRoutes *s){
    return !s->source&&!s->draining;
}
static inline void usb_routes_stop(UsbRoutes *s,enum UsbDeviceEvent why){
    UsbClass *c=s->source;
    if(!c)return;
    // Unregister first. The host retains outstanding DMA jobs and no longer
    // delivers them to us. Peripheral callbacks can still arrive later.
    s->source=NULL;s->result=why;s->draining++;
    usb_class_unregister(c);
    for(unsigned i=0;i<s->count;i++){
        UsbRelay *r=&s->routes[i].relay;
        if(!r->packet.queued)continue;
        UsbPipe *p=r->sending?&r->to:&r->from;
        if(p->generation){s->draining++;usb_pipe_cancel(p);}
        else r->packet.queued=0;
    }
    s->draining--;
}
// A fresh configuration may reuse an address for a different function.
// Require a new selection instead of replaying old requests into it.
static inline void usb_routes_device(UsbRoutes *s,enum UsbDeviceEvent event){
    if(event==USB_DEV_RESET||event==USB_DEV_DETACH||event==USB_DEV_ERROR||
       event==USB_DEV_CONFIG||event==USB_DEV_INTERFACE||event==USB_DEV_HALT)
        usb_routes_stop(s,event);
}
static int usb_route_queue(const UsbPipe *p,UsbTransfer *t){
    UsbRoute *r=p->owner;
    UsbRoutes *s=r->group;
    if(!s->source||!usb_class_submit(s->source->bound,p->address,t->bytes,r-s->routes,t->data))return 0;
    t->queued=1;
    return 1;
}
static void usb_route_done(UsbRelay *link,enum UsbDeviceEvent status,unsigned n){
    UsbRoute *r=(UsbRoute *)link;
    UsbRoutes *s=r->group;
    if(!s->source){s->draining--;return;}
    if(status!=USB_DEV_COMPLETE){usb_routes_stop(s,status);return;}
    if(s->complete){
        s->draining++;
        s->complete(r,n);
        s->draining--;
    }
    if(s->source&&!usb_relay_start(link,link->from,link->to,usb_route_done))
        usb_routes_stop(s,USB_DEV_ERROR);
}
// Forward DONE and DETACH from the dedicated class. A host job has its
// own DMA buffer. Never write to a withdrawn peripheral's borrowed arena.
static inline void usb_routes_host(UsbRoutes *s,UsbClass *c,unsigned event){
    if(s->source!=c)return;
    if(event==USB_CLASS_DETACH){usb_routes_stop(s,USB_DEV_DETACH);return;}
    if(event!=USB_CLASS_DONE)return;
    UsbJob *j=c->bound->completed;
    if(j->tag>=s->count)goto fail;
    UsbRoute *r=s->routes+j->tag;
    UsbRelay *link=&r->relay;
    UsbTransfer *t=&link->packet;
    unsigned n=j->request.actual;
    if(!t->queued||j->address!=r->source||link->sending==!!(j->address&128)||
       n>t->bytes||j->request.result!=USB_DEV_COMPLETE)goto fail;
    // The relay consumes this read during done(), before the host recycles j.
    if(j->address&128)t->data=j->request.data;
    else if(n!=t->bytes)goto fail;
    t->queued=0;
    t->done(t,USB_DEV_COMPLETE,n);
    return;
fail:
    usb_routes_stop(s,USB_DEV_ERROR);
}
static inline int usb_route_matches(UsbClassEndpoint src,const UsbDeviceEndpoint *ep){
    return ep&&ep->data&&src.kind==ep->type&&src.payload==ep->payload&&
           (src.kind==USB_PIPE_BULK||src.kind==USB_PIPE_INTERRUPT);
}
// Optional discovery for one explicitly selected interface. Use only live
// endpoints from the active alternate on each side. Ambiguity needs a map.
static inline unsigned usb_routes_match(const UsbBinding *b,unsigned iface,UsbDevicePort *port,
                                        UsbRoute *routes,unsigned capacity){
    if(!b||!port||!port->configured||!routes)return 0;
    unsigned count=0,taken=0;
    for(unsigned m=b->mask;m;m&=m-1){
        unsigned i=__builtin_ctz(m),a=usb_address_from_dci(i),t=0;
        UsbClassEndpoint src=b->endpoint[i];
        if(src.iface!=iface)continue;
        if(count>=capacity||routes[count].relay.packet.queued)return 0;
        for(unsigned bits=(a&128?port->caps.in:port->caps.out)&~1u;bits;bits&=bits-1){
            unsigned address=(a&128)|__builtin_ctz(bits);
            const UsbDeviceEndpoint *ep=port->endpoint(port,address);
            if(!usb_route_matches(src,ep))continue;
            if(t||ep->busy||ep->halted)return 0;
            t=address;
        }
        if(!t||(taken&(1u<<usb_dci(t))))return 0;
        taken|=1u<<usb_dci(t);
        routes[count].source=a;routes[count++].target=t;
    }
    return count;
}
// Preflight the entire selected map before posting the first request.
// Rebind after configuration or alternate changes. Never split packets,
// infer a device identity or claim an interface owned by another class.
static inline int usb_routes_start(UsbRoutes *s,UsbClass *c,UsbDevicePort *port,
                                   UsbRoute *routes,unsigned count){
    UsbBinding *b=c?c->bound:NULL;
    if(!s||!usb_routes_idle(s)||!b||b->driver!=c||b->builtin==c||b->pending||usb_class_find(c->id)!=c||
       !port||!port->configured||!routes||!count||count>30)return 0;
    unsigned used=0,taken=0;
    for(unsigned i=0;i<count;i++){
        UsbRoute *r=routes+i;
        unsigned a=r->source,t=r->target;
        if(!usb_class_owns(b,a)||!usb_valid_ep(t)||((a^t)&128)||r->relay.packet.queued)return 0;
        unsigned in=1u<<usb_dci(a),out=1u<<usb_dci(t);
        if((used&in)||(taken&out))return 0;
        used|=in;taken|=out;
        UsbClassEndpoint src=b->endpoint[usb_dci(a)];
        UsbPipe dev=usb_device_pipe(port,t);
        const UsbDeviceEndpoint *ep=dev.owner?usb_device_live(&dev):NULL;
        if(!usb_route_matches(src,ep)||ep->busy||ep->halted)return 0;
        UsbPipe host={.owner=r,.address=a,.data=dev.data,.capacity=dev.payload,
                      .payload=dev.payload,.kind=dev.kind,.queue=usb_route_queue};
        r->group=s;
        r->relay.from=a&128?host:dev;
        r->relay.to=a&128?dev:host;
    }
    s->source=c;s->routes=routes;s->count=count;s->result=USB_DEV_COMPLETE;
    for(unsigned i=0;i<count;i++){
        UsbRelay *link=&routes[i].relay;
        if(!usb_relay_start(link,link->from,link->to,usb_route_done)){
            usb_routes_stop(s,USB_DEV_ERROR);return 0;
        }
    }
    return 1;
}
