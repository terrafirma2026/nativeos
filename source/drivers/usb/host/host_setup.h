// Attach-time requests run inside the topology task. Only the public
// control entry point acquires the slot lock.
#pragma once
#include "../transfer.h"
static inline int usb_host_setup(XSlot *s,UsbSetup q){
    return !s->retiring&&q.length<=4096&&xctrl(s,q.type|(q.request<<8),q.value,q.index,q.length);
}
static inline int xclass_setup(void *ctx,UsbSetup q){return usb_host_setup(ctx,q);}
// Commit a bulk pair or one/two independent interrupt inputs in one command.
static int usb_host_pair(XSlot *s,UsbInterface first,UsbInterface second,int bulk){
    if(s->retiring||!first.in||!xring(s->host,&s->rx))return 0;
    if((bulk||second.in)&&!xring(s->host,&s->tx))return 0;
    xcontext(s,0);
    xendpoint(s,&s->rx,first.in,bulk?X_BULK_IN:X_INTERRUPT_IN,first.bytes,bulk?0:first.interval);
    if(bulk)xendpoint(s,&s->tx,first.out,X_BULK_OUT,first.out_bytes,0);
    else if(second.in)xendpoint(s,&s->tx,second.in,X_INTERRUPT_IN,second.bytes,second.interval);
    return xcommit_endpoints(s)&&!s->retiring;
}
