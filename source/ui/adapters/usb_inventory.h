#include "filesystem/usb_format.h"
// Query only attached drivers. Discovery and register access stay off the UI path.
static void xhci_info(const XHost *h,PciInfo *device){
    device->ports=h->ports;device->dma_bits=h->dma_bits;
    device->status=h->state==X_RUNNING?DEVICE_RUNNING:DEVICE_STOPPED;
    device->reason=xirq_error(h->state);
}
#ifdef NATIVE_ARM64
static void usb_controller_info(unsigned i,PciInfo *device){
#ifdef BOARD_EHCI
    for(unsigned j=0;j<ehci_count;j++)if(ehci_bus[j].slot==i){
        device->ports=eh_hosts[j].ports;
        device->status=eh_hosts[j].active&&eh_hosts[j].online?DEVICE_RUNNING:DEVICE_STOPPED;
        return;
    }
#endif
    for(unsigned j=0;j<xhost_count;j++)if(xhosts[j].controller==i){
        device->driver="xHCI";
        xhci_info(xhosts+j,device);
        return;
    }
#ifdef BOARD_OHCI
    for(unsigned j=0;j<ohci_count;j++)if(i==ohci_bus[j].slot){
        device->ports=ohci[j].ports;
        device->status=ohci[j].running?DEVICE_RUNNING:DEVICE_STOPPED;
        return;
    }
#endif
}
#endif
static unsigned hw_usb_count(void){
    unsigned n=0;
#ifdef BOARD_DWC2
    n+=dwc2_hid.role!=0;
#endif
    for(unsigned i=0;i<xhost_count;i++)n+=xhosts[i].used;
#ifdef BOARD_EHCI
    for(unsigned i=0;i<ehci_count;i++)n+=eh_device(i)!=NULL;
#endif
#ifdef BOARD_OHCI
    for(unsigned i=0;i<ohci_count;i++)n+=ohci[i].used;
#endif
    return n;
}
static UsbInfo usb_slot_info(const XSlot *s,unsigned controller){
    if(!s||!s->port||s->retiring)return (UsbInfo){0};
    UsbInfo u={.controller=controller,.port=s->port,.route=s->route,.vid=s->vid,.pid=s->pid,.cls=s->cls,
        .protocol=s->protocol,.ready=s->ready,.ejected=s->ejected,.capacity=s->capacity,
        .ports=s->ports,.speed=s->speed,.diag=s->diag};
    // Borrow the live binding only for this read. Detach clears driver
    // before outstanding transfers and their DMA pages are retired.
    if(s->external&&s->external->driver)u.driver=s->external->driver->name;
    if(s->cls==USB_EXTERNAL)u.ready=s->external&&s->external->driver;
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
static UsbInfo hw_usb(unsigned i){
#ifdef BOARD_DWC2
    if(dwc2_hid.role){
        if(!i)return (UsbInfo){.controller=dwc2_controller,.port=1,.vid=dwc2_hid.vendor,.pid=dwc2_hid.product,
            .cls=USB_HID,.protocol=dwc2_hid.role,.ready=1,.speed=dwc2_hid.speed,
            .interval_us=dwc2_hid.interval,.boot=dwc2_hid.role};
        i--;
    }
#endif
    for(unsigned j=0;j<xhost_count;j++){
        const XHost *h=xhosts+j;
        if(i<h->used)return usb_slot_info(h->slots_used[i],h->controller);
        i-=h->used;
    }
#ifdef BOARD_EHCI
    for(unsigned j=0;j<ehci_count;j++){
        const XSlot *s=eh_device(j);
        if(!s)continue;
        if(!i)return usb_slot_info(s,eh_hosts[j].slot);
        i--;
    }
#endif
#ifdef BOARD_OHCI
    for(unsigned j=0;j<ohci_count;j++){
        const OhHost *h=ohci+j;
        if(i>=h->used){i-=h->used;continue;}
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
    return (UsbInfo){0};
}
