#include "filesystem/usb_format.h"
static unsigned xhci_count(void){
    unsigned n=0;
    for(unsigned i=0;i<xhost_count;i++)n+=xhosts[i].used;
    return n;
}
static UsbInfo xhci_device(unsigned i){
    const XSlot *s=NULL;
    for(unsigned j=0;j<xhost_count;j++){
        const XHost *hc=xhosts+j;
        if(i<hc->used){s=hc->slots_used[i];break;}
        i-=hc->used;
    }
    if(!s||!s->port||s->retiring)return (UsbInfo){0};
    UsbInfo u={.controller=s->host->controller,.port=s->port,.route=s->route,.vid=s->vid,.pid=s->pid,.cls=s->cls,
        .protocol=s->protocol,.ready=s->ready,.ejected=s->ejected,.capacity=s->capacity,
        .ports=s->ports,.speed=s->speed,.diag=s->diag};
    if(s->cls==USB_HID){
        if((s->protocol&HID_KEYS)&&!s->key_plan.bytes)u.boot|=HID_KEYS;
        if(s->mouse&&!s->mouse->layout.count)u.boot|=HID_POINTER;
    }
    if(s->mouse){u.interval_us=s->mouse->interval_us;u.report_rate=s->mouse->rate;}
    for(unsigned k=0;k<X_MOUNTS;k++)if(usb_disk[k]==s){
        u.mount=k+1;u.writable=usb_writable(k);u.format=usb_format(k);break;
    }
    return u;
}
#ifndef BOARD_USB_INVENTORY
static unsigned hw_usb_count(void){return xhci_count();}
static UsbInfo hw_usb(unsigned i){return xhci_device(i);}
#endif
