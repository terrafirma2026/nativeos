// A borrowed, configured data endpoint. Use only until detach or reconfiguration.
// Keep the borrowed DMA region and each submitted request alive through done().
#pragma once
#include "transfer.h"
typedef struct UsbPipe UsbPipe;
struct UsbPipe {
    void *owner;
    uint8_t *data;
    unsigned capacity;
    uint16_t payload;
    uint8_t address,kind;
    int (*queue)(const UsbPipe *,UsbTransfer *);
    int (*stop)(const UsbPipe *);
    uint32_t generation; // device-port registration, zero for host pipes
};
// Select a larger caller-owned DMA arena for queued I/O. The backend still
// checks addressability, alignment and transfer limits on each submission.
static inline UsbPipe usb_pipe_region(UsbPipe p,uint8_t *base,unsigned capacity){
    if(!p.queue||!base||!capacity||capacity-1>UINTPTR_MAX-(uintptr_t)base)return (UsbPipe){0};
    p.data=base;p.capacity=capacity;
    return p;
}
static inline int usb_pipe_submit(const UsbPipe *p,UsbTransfer *r){
    if(!p||!p->queue||!r||r->queued||!r->done||!r->data)return 0;
    uintptr_t offset=(uintptr_t)r->data-(uintptr_t)p->data;
    if(offset>=p->capacity||r->bytes>p->capacity-offset)return 0;
    return p->queue(p,r);
}
static inline int usb_pipe_cancel(const UsbPipe *p){
    return p&&p->stop&&p->stop(p);
}
