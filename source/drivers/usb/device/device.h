// Native USB peripheral API. Calls and callbacks run on the I/O foreground.
#pragma once
#include "../pipe.h"

typedef struct {
    const uint8_t *data;
    uint16_t size;
} UsbDescriptor;
typedef struct {
    const uint8_t *device;             // 18 bytes, EP0 max packet 64
    const UsbDescriptor *full,*high;   // one tree per configuration at each speed
    unsigned count;
    uint8_t *arena;                    // dedicated DMA storage, 64-byte aligned
    unsigned bytes;
    void *context;
    // OUT data is complete on entry. For IN, fill data and return the byte count.
    // Return zero for an accepted write, negative to stall.
    int (*control)(void *,const UsbSetup *,uint8_t *data,unsigned capacity);
    void (*event)(void *,enum UsbDeviceEvent,unsigned key,unsigned value);
} UsbDeviceProfile;
typedef struct {
    uint16_t in,out,fifo_words,max_control;
    uint8_t tx_fifos,high_speed,remote_wake,transactions;
    unsigned max_bytes,max_packets;
    uint8_t types; // bit per supported USB_PIPE_* data type
    uint8_t iso_transactions,iso_interval; // zero inherits transactions and USB 2 limit
} UsbDeviceCaps;
typedef struct {
    uint8_t *data;
    uint16_t size;
    uint8_t type,interval,busy,halted,transactions;
    uint16_t payload; // bytes per service interval, or one bulk packet
} UsbDeviceEndpoint;
typedef UsbTransfer UsbDeviceTransfer;
typedef struct UsbDevicePort UsbDevicePort;
struct UsbDevicePort {
    UsbDeviceCaps caps;
    uint8_t connected,address,configured,high,suspended,wakeup;
    int (*configure)(const UsbDeviceProfile *);
    int (*connect)(int on);
    const UsbDeviceEndpoint *(*endpoint)(unsigned address);
    int (*submit)(unsigned address,unsigned bytes);
    int (*enqueue)(unsigned address,UsbDeviceTransfer *);
    int (*cancel)(unsigned address);
    int (*halt)(unsigned address,int on);
    int (*wake)(void);
    unsigned (*frame)(void); // 11-bit frame, even at high speed
    // Owned by the foreground registry. Zero before first registration.
    uint32_t generation;
    UsbDevicePort *next;
};

// Drivers own the port storage. Discovery only returns ready controllers.
int usb_device_register(UsbDevicePort *port);
int usb_device_unregister(UsbDevicePort *port);
UsbDevicePort *usb_device_port(void);
static inline UsbDevicePort *usb_device_next(const UsbDevicePort *port){
    return port?port->next:0;
}

static inline int usb_device_live(const UsbPipe *p){
    UsbDevicePort *d=p->owner;
    if(d->generation!=p->generation)return 0;
    const UsbDeviceEndpoint *ep=d->endpoint(p->address);
    return ep&&ep->payload==p->payload&&ep->type==p->kind;
}
static inline int usb_device_queue_pipe(const UsbPipe *p,UsbTransfer *r){
    UsbDevicePort *d=p->owner;
    return usb_device_live(p)&&d->enqueue(p->address,r);
}
static inline int usb_device_stop_pipe(const UsbPipe *p){
    UsbDevicePort *d=p->owner;
    return usb_device_live(p)&&d->cancel(p->address);
}
static inline UsbPipe usb_device_pipe(UsbDevicePort *d,unsigned address){
    const UsbDeviceEndpoint *ep=d&&d->generation&&usb_valid_ep(address)?d->endpoint(address):0;
    if(!ep)return (UsbPipe){0};
    return (UsbPipe){d,ep->data,ep->payload,ep->payload,address,ep->type,
                     usb_device_queue_pipe,usb_device_stop_pipe,d->generation};
}
