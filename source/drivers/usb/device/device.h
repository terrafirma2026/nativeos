// Native USB peripheral API. Calls and callbacks run on the I/O foreground.
#pragma once
#include "../pipe.h"

typedef struct {
    const uint8_t *data;
    uint16_t size;
} UsbDescriptor;
enum { USB_CONTROL_DEFER=-4096 };
typedef struct {
    const uint8_t *device;             // 18 bytes, EP0 max packet 64
    const UsbDescriptor *full,*high;   // one tree per configuration at each speed
    unsigned count;
    uint8_t *arena;                    // dedicated DMA storage, 64-byte aligned
    unsigned bytes;
    void *context;
    // OUT data is complete on entry. For IN, fill data and return the byte count.
    // Return zero for an accepted write, USB_CONTROL_DEFER to finish later,
    // or another negative result to stall.
    int (*control)(void *,const UsbSetup *,uint8_t *data,unsigned capacity);
    void (*event)(void *,enum UsbDeviceEvent,unsigned key,unsigned value);
    const UsbDescriptor *super; // optional SuperSpeed trees, matching full/high by index
    uint8_t reconnect; // keep this profile armed across cable changes until connect(0)
} UsbDeviceProfile;
typedef struct {
    uint16_t in,out,fifo_words,max_control;
    uint8_t tx_fifos,high_speed,remote_wake,transactions;
    unsigned max_bytes,max_packets;
    uint8_t types; // bit per supported USB_PIPE_* data type
    uint8_t super_speed;
    uint8_t iso_transactions,iso_interval; // zero inherits transactions and USB 2 limit
    uint8_t reconnect; // independent VBUS interrupts available
    uint8_t fixed_config; // one configuration with no alternate settings
    uint16_t max_config; // maximum tree size, zero for streaming EP0
} UsbDeviceCaps;
typedef struct {
    uint8_t *data;
    uint16_t size;
    uint8_t type,interval,busy,halted,transactions,burst;
    uint16_t payload; // bytes per service interval, or one bulk packet
} UsbDeviceEndpoint;
typedef UsbTransfer UsbDeviceTransfer;
typedef struct UsbDevicePort UsbDevicePort;
struct UsbDevicePort {
    UsbDeviceCaps caps;
    uint8_t connected,address,configured,high,suspended,wakeup,super;
    uint8_t sel[6]; // SET_SEL system and peripheral latency values
    uint16_t isoch_delay; // host SET_ISOCH_DELAY, ns
    int (*configure)(UsbDevicePort *,const UsbDeviceProfile *);
    int (*connect)(UsbDevicePort *,int on);
    const UsbDeviceEndpoint *(*endpoint)(UsbDevicePort *,unsigned address);
    int (*submit)(UsbDevicePort *,unsigned address,unsigned bytes);
    int (*enqueue)(UsbDevicePort *,unsigned address,UsbDeviceTransfer *);
    int (*cancel)(UsbDevicePort *,unsigned address);
    int (*halt)(UsbDevicePort *,unsigned address,int on);
    int (*wake)(UsbDevicePort *);
    unsigned (*frame)(UsbDevicePort *); // 11-bit frame, even at high speed
    void (*reply)(UsbDevicePort *,const uint8_t *,int);
    uint32_t setup_id; // replaced on each SETUP, including superseding requests
    // Owned by the foreground registry. Zero before first registration.
    uint32_t generation;
    UsbDevicePort *next;
};

// Drivers own the port storage. Discovery only returns ready controllers.
int usb_device_register(UsbDevicePort *port);
void usb_device_renew(UsbDevicePort *port);
int usb_device_unregister(UsbDevicePort *port);
UsbDevicePort *usb_device_port(void);
static inline UsbDevicePort *usb_device_next(const UsbDevicePort *port){
    return port?port->next:0;
}

static inline const UsbDeviceEndpoint *usb_device_live(const UsbPipe *p){
    // Hot-plug controllers can release their storage after unregister.
    UsbDevicePort *d=usb_device_port();
    while(d&&d!=p->owner)d=d->next;
    if(!d||d->generation!=p->generation)return 0;
    const UsbDeviceEndpoint *ep=d->endpoint(d,p->address);
    return ep&&ep->payload==p->payload&&ep->type==p->kind?ep:0;
}
static inline int usb_device_queue_pipe(const UsbPipe *p,UsbTransfer *r){
    UsbDevicePort *d=p->owner;
    return usb_device_live(p)&&d->enqueue(d,p->address,r);
}
static inline int usb_device_stop_pipe(const UsbPipe *p){
    UsbDevicePort *d=p->owner;
    return usb_device_live(p)&&d->cancel(d,p->address);
}
// SuperSpeed periodic OUT may declare a non-integral final packet.
// DMA receives whole packets, while payload is the wire limit.
static inline unsigned usb_device_capacity(const UsbDeviceEndpoint *ep,unsigned address){
    unsigned n=ep->payload,m=ep->size;
    if((address&128)||!m||n==m)return n;
    return ((n+m-1)/m)*m;
}
static inline UsbPipe usb_device_pipe(UsbDevicePort *d,unsigned address){
    const UsbDeviceEndpoint *ep=d&&d->generation&&usb_valid_ep(address)?d->endpoint(d,address):0;
    if(!ep)return (UsbPipe){0};
    return (UsbPipe){d,ep->data,usb_device_capacity(ep,address),ep->payload,address,ep->type,
                     usb_device_queue_pipe,usb_device_stop_pipe,d->generation};
}
