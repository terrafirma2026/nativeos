// CH347T mode 3. UART and JTAG are independent vendor interfaces.
// Binding must not drive pins, change baud rate or reset a connected board.
#pragma once
#include "../class.h"
typedef struct Ch347 Ch347;
typedef void (*Ch347Done)(Ch347 *,unsigned,enum UsbDeviceEvent,const uint8_t *,unsigned);
struct Ch347 {
    UsbClass usb;
    uint8_t pipe[4];
    Ch347Done done[4];
};
enum { CH_UART_OUT,CH_UART_IN,CH_JTAG_OUT,CH_JTAG_IN };
static inline int ch347_transfer(Ch347 *c,unsigned pipe,const uint8_t *out,unsigned n,Ch347Done done){
    if(!c||pipe>=4||!done||c->done[pipe]||!n||!c->pipe[pipe]||(!(pipe&1)&&!out))return 0;
    if(!usb_class_submit(c->usb.bound,c->pipe[pipe],n,pipe,out))return 0;
    c->done[pipe]=done;
    return 1;
}
static void ch347_event(UsbClass *d,unsigned event){
    Ch347 *c=d->context;
    if(event==USB_CLASS_ATTACH){
        UsbBinding *b=d->bound;
        // Each vendor pipe needs both directions on the same interface.
        for(unsigned i=0;i<4;i+=2){
            unsigned ep=i==CH_UART_OUT?8:12;
            const UsbClassEndpoint *pair=b->endpoint+ep;
            if(((b->mask>>ep)&3)!=3||pair[0].kind!=USB_PIPE_BULK||
               pair[1].kind!=USB_PIPE_BULK||pair[0].iface!=pair[1].iface){
                usb_class_unregister(d);return;
            }
            c->pipe[i]=usb_address_from_dci(ep);
            c->pipe[i+1]=usb_address_from_dci(ep+1);
        }
        if(b->endpoint[8].iface==b->endpoint[12].iface)usb_class_unregister(d);
    }else if(event==USB_CLASS_DETACH){
        for(unsigned i=0;i<4;i++)if(c->done[i]){
            Ch347Done fn=c->done[i];c->done[i]=NULL;
            fn(c,i,USB_DEV_CANCELLED,NULL,0);
        }
    }else{
        UsbJob *j=d->bound->completed;
        unsigned i=j->tag;
        if(i>=4||!c->done[i])return;
        Ch347Done fn=c->done[i];c->done[i]=NULL;
        fn(c,i,j->request.result,i&1?j->request.data:NULL,j->request.actual);
    }
}
