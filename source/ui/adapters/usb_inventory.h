#include "filesystem/usb_format.h"
// Query only attached drivers. Discovery and register access stay off the UI path.
static void xhci_info(const XHost *h,PciInfo *device){
    device->ports=h->ports;device->dma_bits=h->dma_bits;
    device->status=h->state==X_RUNNING?DEVICE_RUNNING:DEVICE_STOPPED;
    device->reason=xirq_error(h->state);
}
#ifdef NATIVE_ARM64
static void usb_controller_info(unsigned i,PciInfo *device){
    if(!usb_owner[i])return;
    switch(device->cls){
#ifdef BOARD_EHCI
    case 0x0c0320:{
        const EhHost *h=eh_hosts+usb_owner[i]-1;
        device->ports=h->ports;
        device->status=h->active&&h->online?DEVICE_RUNNING:DEVICE_STOPPED;
        break;
    }
#endif
#ifdef BOARD_OHCI
    case 0x0c0310:{
        const OhHost *h=ohci+usb_owner[i]-1;
        device->ports=h->ports;
        device->status=h->running?DEVICE_RUNNING:DEVICE_STOPPED;
        break;
    }
#endif
    case 0x0c0330:{
        const XHost *h=xhost_at(i);
        if(h){device->driver="xHCI";xhci_info(h,device);}
        break;
    }
    }
}
#endif
// Keep host-local indices. Removing a device on one controller never
// shifts a reference on another. Only a visible row needs a full snapshot.
enum { REF_XHCI=0,REF_EHCI=1<<16,REF_OHCI=2<<16,REF_DWC2=3<<16 };
static void index_slot(unsigned ref,unsigned controller,const XSlot *s){
    if(s&&!s->retiring)port_add(ref,controller,s->port,s->route,s->cls==USB_HUB);
}
static unsigned hw_usb_revision(void){return usb_revision;}
static void hw_usb_index(void){
#ifdef BOARD_DWC2
    if(dwc2_hid.role)port_add(REF_DWC2,dwc2_controller,1,0,0);
#endif
    for(unsigned j=0;j<xhost_count;j++){
        const XHost *h=xhosts+j;
        for(unsigned i=0;i<h->used;i++)index_slot(REF_XHCI|(j<<8)|i,h->controller,h->slots_used[i]);
    }
#ifdef BOARD_EHCI
    for(unsigned j=0;j<ehci_count;j++)index_slot(REF_EHCI|(j<<8),eh_hosts[j].slot,eh_device(j));
#endif
#ifdef BOARD_OHCI
    for(unsigned j=0;j<ohci_count;j++){
        const OhHost *h=ohci+j;
        for(unsigned i=0;i<h->used;i++){
            const OhDevice *s=h->dev[i];
            if(s&&s->roles)port_add(REF_OHCI|(j<<8)|i,h->slot,s->root+1,s->route,!!s->ports);
        }
    }
#endif
}
static UsbInfo usb_slot_info(const XSlot *s,unsigned controller){
    if(!s||!s->port||s->retiring)return (UsbInfo){0};
    UsbInfo u={.controller=controller,.port=s->port,.route=s->route,.vid=s->vid,.pid=s->pid,.cls=s->cls,
        .protocol=s->protocol,.ready=s->ready,.ejected=s->ejected,.capacity=s->capacity,
        .ports=s->ports,.speed=s->speed,.diag=s->diag};
    // Borrow the live binding only for this read. Detach clears driver
    // before outstanding transfers and their DMA pages are retired.
    if(s->external&&s->external->driver){
        UsbClass *d=s->external->driver;
        u.driver=d->name;u.radio=usb_radio(d);
        if(s->external->builtin==d)u.status=usb_builtin_status(d);
    }
    if(s->cls==USB_EXTERNAL)u.ready=s->external&&s->external->driver;
    if(s->cls==USB_HID){
        if((s->protocol&HID_KEYS)&&!s->key_plan.bytes)u.boot|=HID_KEYS;
        if(s->mouse&&!s->mouse->layout.count)u.boot|=HID_POINTER;
    }
    if(s->mouse){u.interval_us=s->mouse->interval_us;u.report_rate=s->mouse->rate;}
    if(s->cls==USB_STORAGE)for(unsigned k=0;k<X_MOUNTS;k++)if(usb_disk[k]==s){
        u.mount=k+1;u.writable=usb_writable(k);u.format=usb_format(k);break;
    }
    return u;
}
static UsbInfo hw_usb(unsigned ref){
    unsigned j=(ref>>8)&255,i=ref&255;
    switch(ref&0x30000){
    case REF_XHCI:
        if(j<xhost_count&&i<xhosts[j].used)
            return usb_slot_info(xhosts[j].slots_used[i],xhosts[j].controller);
        break;
#ifdef BOARD_DWC2
    case REF_DWC2:
        if(dwc2_hid.role)return (UsbInfo){.controller=dwc2_controller,.port=1,.vid=dwc2_hid.vendor,.pid=dwc2_hid.product,
            .cls=USB_HID,.protocol=dwc2_hid.role,.ready=1,.speed=dwc2_hid.speed,
            .interval_us=dwc2_hid.interval,.boot=dwc2_hid.role};
        break;
#endif
#ifdef BOARD_EHCI
    case REF_EHCI:
        if(j<ehci_count)return usb_slot_info(eh_device(j),eh_hosts[j].slot);
        break;
#endif
#ifdef BOARD_OHCI
    case REF_OHCI:{
        if(j>=ohci_count||i>=ohci[j].used)break;
        const OhHost *h=ohci+j;
        const OhDevice *s=h->dev[i];
        if(!s||!s->roles)break;
        if(s->ports)return (UsbInfo){.controller=h->slot,.port=s->root+1,.route=s->route,.vid=s->vid,
            .pid=s->pid,.cls=USB_HUB,.ports=s->ports,.ready=1,.speed=1};
        unsigned boot=(!s->keys.bytes?HID_KEYS:0)|(!s->mouse.layout.count?HID_POINTER:0);
        return (UsbInfo){.controller=h->slot,.port=s->root+1,.route=s->route,.vid=s->vid,.pid=s->pid,.cls=USB_HID,
            .protocol=s->roles,.ready=1,.speed=(s->ep0&8192)?2:1,.boot=boot&s->roles,
            .interval_us=1000*s->input[!s->input[0].interval].interval,
            .report_rate=s->mouse.rate};
    }
#endif
    }
    return (UsbInfo){0};
}
