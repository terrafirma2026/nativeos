// Shared endpoint queues. The controller arms a transfer and reports its residual.
#pragma once
#include "device.h"

typedef struct {
    UsbDeviceTransfer *head,*tail;
    unsigned bytes;
    uint8_t depth;
} UsbDeviceQueue;

static int usb_queue_add(UsbDeviceQueue *q,UsbDeviceEndpoint *ep,UsbDeviceTransfer *r,
                         unsigned n,int in,const UsbDeviceCaps *caps){
    if(ep->halted||!ep->size||n>caps->max_bytes||
       (ep->type!=USB_DEVICE_BULK&&n>ep->payload)||
       (!in&&(!n||n%ep->size))||n>caps->max_packets*ep->size)return 0;
    if(r){
        if(r->queued||!r->done||!r->data||((uintptr_t)r->data&63)||
           q->depth>=USB_DEVICE_QUEUE_DEPTH||(ep->busy&&!q->head))return 0;
        r->queued=1;r->next=0;
        if(q->tail)q->tail->next=r;
        else q->head=r;
        q->tail=r;q->depth++;
    }else if(ep->busy||n>ep->payload)return 0;
    if(!ep->busy){ep->busy=1;q->bytes=n;}
    return 1;
}
// Detach the list before handing back storage. Only the head can have failed in hardware.
static void usb_queue_drain(UsbDeviceQueue *q,enum UsbDeviceEvent first){
    UsbDeviceTransfer *r=q->head;
    *q=(UsbDeviceQueue){0};
    while(r){
        UsbDeviceTransfer *next=r->next;
        r->next=0;r->queued=0;
        r->done(r,first,0);
        first=USB_DEV_CANCELLED;
        r=next;
    }
}
// Start the next request before calling the producer. A completed request can
// immediately be enqueued again without changing the order of older requests.
static int usb_queue_finish(UsbDeviceQueue *q,UsbDeviceEndpoint *ep,enum UsbDeviceEvent event,
                            unsigned bytes,unsigned i,void (*arm)(unsigned)){
    UsbDeviceTransfer *r=q->head;
    if(!r){ep->busy=0;return 0;}
    if(event!=USB_DEV_COMPLETE){
        usb_queue_drain(q,event);
        ep->busy=0;
        return 1;
    }
    q->head=r->next;r->next=0;r->queued=0;q->depth--;
    if(q->head){q->bytes=q->head->bytes;arm(i);}
    else{q->tail=0;ep->busy=0;}
    r->done(r,event,bytes);
    return 1;
}
