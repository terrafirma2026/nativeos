// Built-in class instances follow the host slot, never a global VID/PID.
#pragma once
#include <stddef.h>
#include "ft60x.h"
#include "ch347.h"
#include "bluetooth.h"
#include "../external/controller.h"
enum { USB_FT60X=1,USB_CH347,USB_BT,USB_EXTERNAL_PORT };
static unsigned usb_builtin_kind(unsigned id,const uint8_t *cfg){
    if(id==0x601e0403||id==0x601f0403)return USB_FT60X;
    if(id==0x55dd1a86)return USB_CH347;
    if(id==0x0a2b8087)return USB_BT;
    const uint8_t *f=usb_alt(cfg,0,0);
    // Explicit interface signature. Never probe an arbitrary vendor device.
    if(f&&f[5]==255&&f[6]==0xec&&f[7]==XU_VERSION&&
       cfg+usb_word(cfg+2)-(f+f[0])>=6&&!memcmp(f+f[0],"\x06\x24XUDC",6))return USB_EXTERNAL_PORT;
    return f&&f[5]==0xe0&&f[6]==1&&f[7]==1?USB_BT:0;
}
static UsbClass *usb_builtin_create(UsbBinding *b,unsigned kind){
    _Static_assert(sizeof(Ft60x)<=4096&&sizeof(Ch347)<=4096&&sizeof(BtUsb)<=4096,"USB class instance");
    UsbClass *d=b->allocate(b->owner,0);
    if(!d)return NULL;
    *d=(UsbClass){.id=b->id,.context=d};
    if(kind==USB_EXTERNAL_PORT){d->event=xu_event;d->name="External USB controller";}
    if(kind==USB_FT60X){d->event=ft60x_event;d->name=b->id==0x601f0403?"FT601 FIFO":"FT600 FIFO";}
    if(kind==USB_CH347){d->event=ch347_event;d->name="CH347T UART/JTAG";}
    if(kind==USB_BT){d->event=bt_usb_event;d->name=b->id==0x0a2b8087?"Intel Bluetooth":"Bluetooth HCI";}
    b->builtin=d;
    return d;
}
static inline BtRadio *usb_radio(const UsbClass *d){
    return d&&d->event==bt_usb_event?&((BtUsb *)d)->radio:NULL;
}
static const char *usb_builtin_status(const UsbClass *d){
    if(d&&d->event==xu_event){
        const UsbDevicePort *p=&((ExternalUsb *)d)->f.port;
        return p->configured?"Configured":p->generation?"Available":"Negotiating";
    }
    BtRadio *r=usb_radio(d);
    if(r)return bt_status(r);
    if(d&&d->event==ft60x_event)return ((Ft60x *)d)->state==FT60X_READY?"Open":"Attached";
    return "Ready";
}
