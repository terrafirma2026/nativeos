// Driver selection is cold. The selected drivers own their IRQs, DMA and
// device state. No registry lookup is needed on a transfer completion.
static int driver_bind_usb(XSlot *s,const UsbConfig *config,unsigned cfg){
    UsbInterface f=config->function;
    s->cls=f.cls;s->in=f.in;s->out=f.out;s->protocol=f.protocol;
    // Storage prepares both bulk rings before SET_CONFIGURATION. HID and
    // hubs need class descriptors from the configured device first.
    if(f.cls==USB_STORAGE&&!xstorage_pipes(s,f))return 0;
    if(!xctrl(s,0x900,cfg,0,0)||s->retiring)return 0;
    switch(f.cls){
    case USB_HID:return xhid(s,config);
    case USB_AUDIO:return ua_bind(s,config->audio);
    case USB_STORAGE:
        s->storage_probe=1;s->probe_due=ticks()+ticks_ms(50);
        return 0; // Defer readiness until capacity and write policy are known.
    case USB_HUB:return xhub_bind(s,f);
    default:return 0;
    }
}

static __attribute__((cold)) void usb_online(Device *devices,unsigned device_count,unsigned first){
    if(xhosts||usb_closing)return;
    unsigned n=0;
    for(unsigned i=0;i<device_count;i++)if((devices[i].class_rev>>8)==0x0c0330)n++;
    if(!n)return;
    xhosts=xpage(NULL,(n*sizeof(*xhosts)+4095)/4096);
    if(!xhosts)return;
    for(unsigned i=0;i<device_count;i++){
        Device *d=devices+i;
        if((d->class_rev>>8)!=0x0c0330)continue;
        XHost *hc=xhosts+xhost_count++;
        hc->dev=d;hc->controller=first+i;hc->state=1;
    }
    usb_starting=n;
    // io_submit prepends tasks. Queue in reverse PCI order for cold boot.
    while(n){
        XHost *hc=xhosts+--n;
        if(!io_park)xonline(hc);
        else if(!task_start(&hc->task,hc,xonline_run)){
            hc->state=0;usb_starting--;
        }
    }
}
