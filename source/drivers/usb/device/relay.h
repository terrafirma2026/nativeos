// One asynchronous packet at a time per route. The caller owns both pipe
// leases and both buffers through completion. Separate routes may overlap.
#pragma once
#include "device.h"
#include <string.h>
typedef struct UsbRelay UsbRelay;
typedef void (*UsbRelayDone)(UsbRelay *,enum UsbDeviceEvent,unsigned);
struct UsbRelay {
    UsbPipe from,to;
    UsbTransfer packet;
    UsbRelayDone done;
    uint8_t sending;
};
static inline void usb_relay_step(UsbTransfer *,enum UsbDeviceEvent,unsigned);
static inline int usb_relay_forward(UsbRelay *link,const uint8_t *data,unsigned n){
    UsbPipe *to=&link->to;
    if(n>to->capacity)return 0;
    // Validate a removable port once, before writing the borrowed buffer.
    // No foreground callback can invalidate that lease before enqueue.
    UsbDevicePort *d=to->generation?to->owner:0;
    if(to->generation){
        const UsbDeviceEndpoint *ep=usb_device_live(to);
        if(!ep||ep->halted||(ep->busy&&to->data==ep->data))return 0;
    }
    if(data!=to->data)memmove(to->data,data,n);
    link->sending=1;
    link->packet=(UsbTransfer){.data=to->data,.bytes=n,.context=link,.done=usb_relay_step};
    return d?d->enqueue(d,to->address,&link->packet):usb_pipe_submit(to,&link->packet);
}
// Forward an already completed report or the read half of a pipe route.
static inline int usb_relay_send(UsbRelay *link,UsbPipe to,const uint8_t *data,unsigned n,UsbRelayDone done){
    if(!link||link->packet.queued||!done||!data||!to.data||!to.queue||!to.capacity)return 0;
    link->to=to;link->done=done;
    return usb_relay_forward(link,data,n);
}
static inline void usb_relay_step(UsbTransfer *r,enum UsbDeviceEvent status,unsigned n){
    UsbRelay *link=r->context;
    if(status==USB_DEV_COMPLETE&&!link->sending){
        if(n<=r->bytes&&usb_relay_forward(link,r->data,n))return;
        status=USB_DEV_ERROR;n=0;
    }
    link->done(link,status,n);
}
static inline int usb_relay_start(UsbRelay *link,UsbPipe from,UsbPipe to,UsbRelayDone done){
    if(!link||link->packet.queued||!done||!from.data||!to.data||
       !from.capacity||!to.capacity||!from.queue||!to.queue)return 0;
    *link=(UsbRelay){.from=from,.to=to,.done=done,
        .packet={.data=from.data,.bytes=from.capacity,.context=link,.done=usb_relay_step}};
    return usb_pipe_submit(&link->from,&link->packet);
}
static inline int usb_relay_cancel(UsbRelay *link){
    return link&&link->packet.queued&&usb_pipe_cancel(link->sending?&link->to:&link->from);
}
