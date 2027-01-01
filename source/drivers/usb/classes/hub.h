// USB hub class control requests. Each host owns its address-zero and
// periodic schedule. Both use the wire format and route limits below.
#pragma once
#include "../transfer.h"
#include "../host/route.h"
typedef struct {
    void *context;
    int (*setup)(void *,UsbSetup);
    uint8_t *data;
    unsigned ss;
} UsbHub;
static inline unsigned hub_bitmap(const uint8_t *data,unsigned bytes,unsigned ports){
    if(!bytes)return 0;
    return (data[0]|(bytes>1?data[1]<<8:0))&((2u<<ports)-1);
}
static inline int hub_descriptor(UsbHub h,unsigned bytes){
    unsigned desc=h.ss?0x2a:0x29;
    if(!h.setup(h.context,(UsbSetup){0xa0,6,desc<<8,0,h.ss?12:7}))return 0;
    unsigned n=h.data[2];
    // Only the fixed fields are used. Some hubs omit a reserved power
    // mask bit. The interrupt endpoint must still cover every port.
    return h.data[1]==desc&&n&&n<=USB_HUB_PORTS&&bytes*8>n&&
           h.data[0]>=(h.ss?12:7+(n+8)/8+(n+7)/8);
}
static inline int hub_read(UsbHub h,unsigned port,uint32_t *status){
    if(!h.setup(h.context,(UsbSetup){port?0xa3:0xa0,0,0,port,4}))return 0;
    const uint8_t *d=h.data;
    uint32_t st=d[0]|(d[1]<<8)|(d[2]<<16)|((uint32_t)d[3]<<24);
    if(status)*status=st;
    // Hub local power and overcurrent use selectors 0 and 1. USB 2
    // port changes use 16..20. SuperSpeed has a different selector map.
    static const uint8_t ss_features[8]={16,0,0,19,20,29,25,26};
    for(unsigned changes=(st>>16)&(!port?3:h.ss?255:31);changes;changes&=changes-1){
        unsigned k=__builtin_ctz(changes);
        unsigned f=!port?k:h.ss?ss_features[k]:16+k;
        if((!port||f)&&!h.setup(h.context,(UsbSetup){port?0x23:0x20,1,f,port,0}))return 0;
    }
    return 1;
}
