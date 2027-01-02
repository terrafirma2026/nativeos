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
    // Optional exclusive DMA region for one in-flight ISO service interval.
    uint8_t *iso_data;
    unsigned iso_bytes;
} UsbRoute;
struct UsbRoutes {
    UsbClass *source;
    UsbClass *control_source;
    UsbDevicePort *control_port;
    uint32_t generation,setup_id;
    UsbRoute *routes;
    unsigned count,draining;
    void (*complete)(UsbRoute *,unsigned);
    enum UsbDeviceEvent result;
};
static inline int usb_routes_idle(const UsbRoutes *s){
    return !s->source&&!s->draining&&!s->control_source;
}
// EP0 is independent of the data endpoints. A descriptor may be requested
// before SET_CONFIGURATION. Keep bus state (address, configuration, halt)
// local and use the host class's existing recipient ownership checks.
static inline int usb_routes_control(UsbRoutes *s,UsbClass *source,UsbDevicePort *p,
                                     UsbSetup q,const uint8_t *data,unsigned cap){
    if(!s||s->control_source||!source||!source->bound||!p||!p->reply||
       (s->source&&s->source!=source)||!p->generation||cap>p->caps.max_control)return -1;
    unsigned kind=q.type&96,recipient=q.type&31;
    if(kind==96||(!kind&&(!(q.type&128)||q.request!=6)))return -1;
    if(recipient==2){
        unsigned i=0;
        if(!s->source)return -1;
        while(i<s->count&&s->routes[i].target!=(q.index&255))i++;
        if(i==s->count)return -1;
        q.index=(q.index&0xff00)|s->routes[i].source;
    }
    // Changing wLength can change the meaning of a vendor request.
    if(q.length>cap)return -1;
    if(!usb_class_service(source->bound,USB_CONTROL,q,0xffff,data))return -1;
    s->control_source=source;s->control_port=p;
    s->generation=p->generation;s->setup_id=p->setup_id;
    return USB_CONTROL_DEFER;
}
static inline void usb_routes_reply(UsbRoutes *s,UsbJob *j){
    UsbDevicePort *p=usb_device_port();
    while(p&&p!=s->control_port)p=p->next;
    s->control_source=NULL;
    if(!p||p->generation!=s->generation||p->setup_id!=s->setup_id)return;
    int n=-1;
    if(j&&j->request.result==USB_DEV_COMPLETE&&j->request.actual<=j->request.bytes){
        if(j->address&128)n=j->request.actual;
        else if(j->request.actual==j->request.bytes)n=0;
    }
    p->reply(p,j?j->request.data:NULL,n);
}
static inline void usb_routes_stop(UsbRoutes *s,enum UsbDeviceEvent why){
    if(s->control_source)usb_routes_reply(s,NULL);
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
    if(c==s->control_source){
        if(event==USB_CLASS_DETACH)usb_routes_reply(s,NULL);
        if(event==USB_CLASS_DONE&&c->bound->completed->op==USB_CONTROL){
            usb_routes_reply(s,c->bound->completed);return;
        }
    }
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
// Periodic work uses the controller's interval scheduling. Compare time in
// microframes since full-speed intervals use frames rather than microframes.
static inline int usb_route_matches(const UsbBinding *b,unsigned i,const UsbDevicePort *port,
                                    const UsbDeviceEndpoint *ep){
    UsbClassEndpoint src=b->endpoint[i];
    if(!ep||!ep->data||src.kind!=ep->type||src.payload!=ep->payload)return 0;
    if(src.kind!=USB_PIPE_ISO)return src.kind==USB_PIPE_BULK||src.kind==USB_PIPE_INTERRUPT;
    if(!b->config||!ep->interval||ep->interval>16||!b->speed||b->speed==2)return 0;
    const uint8_t *p=usb_alt(b->config,src.iface,b->alt[src.iface]);
    if(!p)return 0;
    const uint8_t *end=b->config+usb_word(b->config+2);
    for(p+=*p;p<end&&p[1]!=4;p+=*p){
        if(p[1]!=5||p[2]!=usb_address_from_dci(i))continue;
        return (p[3]&3)==USB_PIPE_ISO&&p[6]&&p[6]<=16&&
               p[6]+(b->speed==1?3:0)==ep->interval+(port->high||port->super?0:3);
    }
    return 0;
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
            if(!usb_route_matches(b,i,port,ep))continue;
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
        UsbPipe dev=usb_device_pipe(port,t);
        const UsbDeviceEndpoint *ep=dev.owner?usb_device_live(&dev):NULL;
        if(!usb_route_matches(b,usb_dci(a),port,ep)||ep->busy||ep->halted)return 0;
        if(r->iso_data){
            if(dev.kind!=USB_PIPE_ISO||((uintptr_t)r->iso_data&63)||r->iso_bytes<dev.capacity)return 0;
            dev=usb_pipe_region(dev,r->iso_data,dev.capacity);
            if(!dev.queue)return 0;
        }
        // Multiple ISO lanes may share an endpoint pair, never a buffer.
        if((used&in)||(taken&out)){
            if(!r->iso_data)return 0;
            for(unsigned k=0;k<i;k++){
                UsbRoute *prior=routes+k;
                if(prior->source==a||prior->target==t)
                    if(prior->source!=a||prior->target!=t||!prior->iso_data)return 0;
            }
        }
        for(unsigned k=0;k<i;k++){
            UsbRelay *prior=&routes[k].relay;
            UsbPipe *other=prior->from.generation?&prior->from:&prior->to;
            uintptr_t x=(uintptr_t)dev.data,y=(uintptr_t)other->data;
            if(x<y?y-x<dev.capacity:x-y<other->capacity)return 0;
        }
        used|=in;taken|=out;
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
