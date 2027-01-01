static void board_device_info(unsigned i,PciInfo *device){
    for(unsigned j=0;j<ohci_count;j++)if(i==ohci_bus[j].slot){
        device->ports=ohci[j].ports;
        device->status=ohci[j].running?DEVICE_RUNNING:DEVICE_STOPPED;
        return;
    }
    if(i<host_first||i-host_first>=xhost_count)return;
    XHost *h=&xhosts[i-host_first];
    device->driver="xHCI";device->ports=h->ports;
    device->status=h->state==X_RUNNING?DEVICE_RUNNING:DEVICE_STOPPED;
    device->reason=xirq_error(h->state);
}
static unsigned hw_usb_count(void){
    unsigned n=xhci_count();
    for(unsigned i=0;i<ohci_count;i++)n+=ohci[i].ports;
    return n;
}
static UsbInfo hw_usb(unsigned i){
    unsigned x=xhci_count();
    if(i<x)return xhci_device(i);
    i-=x;
    for(unsigned j=0;j<ohci_count;j++){
        const OhHost *h=ohci+j;
        if(i>=h->ports){i-=h->ports;continue;}
        const OhHid *s=h->hid[i];
        if(!s||!s->roles)break;
        unsigned boot=(!s->keys.bytes?HID_KEYS:0)|(!s->mouse.layout.count?HID_POINTER:0);
        return (UsbInfo){.controller=h->slot,.port=i+1,.vid=s->vid,.pid=s->pid,.cls=USB_HID,
            .protocol=s->roles,.ready=1,.speed=(s->ep0&8192)?2:1,.boot=boot&s->roles,
            .interval_us=1000*s->input[!s->input[0].interval].interval,
            .report_rate=s->mouse.rate};
    }
    return (UsbInfo){0};
}
