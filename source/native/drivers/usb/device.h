// Native USB peripheral API. Calls and callbacks run on the I/O foreground.
#pragma once
#include "transfer.h"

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
} UsbDeviceCaps;
typedef struct {
    uint8_t *data;
    uint16_t size;
    uint8_t type,interval,busy,halted,transactions;
    uint16_t payload; // bytes per service interval, or one bulk packet
} UsbDeviceEndpoint;
typedef UsbTransfer UsbDeviceTransfer;
typedef struct {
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
} UsbDevicePort;

static inline UsbDevicePort *usb_device_port(void){
#ifdef NATIVE_PI
    extern UsbDevicePort *volatile native_usb_device;
    return native_usb_device;
#else
    return 0;
#endif
}
