// Control-only USB function. No endpoints other than EP0 and no implicit VID/PID.
// The bus driver owns DMA, address programming and the status handshake.
#pragma once
#include <stdint.h>
#include <string.h>
typedef struct {
    uint16_t vendor,product;
    uint8_t address,configured;
} UsbDeviceControl;
static inline unsigned usb_word(const uint8_t *p){return p[0]|((unsigned)p[1]<<8);}

// One packet per reply. A negative result stalls unsupported requests.
static int usb_device_setup(UsbDeviceControl *d,const uint8_t *setup,uint8_t *reply){
    unsigned request=usb_word(setup),value=usb_word(setup+2);
    unsigned index=usb_word(setup+4),length=usb_word(setup+6);
    if(!d->vendor||(index&&!(request==0x82&&index==0x80)))return -1;
    switch(request){
    case 0x0680:{ // GET_DESCRIPTOR
        if(!length)return -1;
        const uint8_t device[]={18,1,0,2,0,0,0,64,d->vendor,d->vendor>>8,d->product,d->product>>8,
                                0,1,0,0,0,1};
        const uint8_t config[]={9,value>>8,18,0,1,1,0,0xc0,0,9,4,0,0,0,0xff,0,0,0};
        static const uint8_t qualifier[]={10,6,0,2,0,0,0,64,1,0};
        const uint8_t *src;
        if(value==0x100)src=device;
        else if(value==0x200||value==0x700)src=config;
        else if(value==0x600)src=qualifier;
        else return -1;
        unsigned size=src==config?sizeof config:src[0];
        if(length>size)length=size;
        memcpy(reply,src,length);
        return (int)length;
    }
    case 0x0500: // SET_ADDRESS
        if(value>127||length||d->configured)return -1;
        d->address=value;return 0;
    case 0x0900: // SET_CONFIGURATION
        if(!d->address||value>1||length)return -1;
        d->configured=value;return 0;
    case 0x0880:
        if(!d->address||value||length!=1)return -1;
        reply[0]=d->configured;return 1;
    case 0x0081:case 0x0082:case 0x0080: // GET_STATUS
        if(value||length!=2||(request==0x81&&!d->configured))return -1;
        reply[0]=request==0x80;reply[1]=0;return 2;
    case 0x0a81:
        if(!d->configured||value||length!=1)return -1;
        reply[0]=0;return 1;
    case 0x0b01:
        return d->configured&&!value&&!length?0:-1;
    default:return -1;
    }
}
