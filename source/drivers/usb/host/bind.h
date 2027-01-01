// The descriptor tree is immutable. Only mixed devices need a copy once
// a built-in class starts using the slot DMA page.
static int driver_bind_usb(XSlot *s,const UsbConfig *cfg,unsigned value){
    UsbInterface f=cfg->function;
    s->cls=f.cls;
    if(f.cls==USB_HUB)return usb_host_setup(s,(UsbSetup){0,9,value,0,0})&&xhub_bind(s,f);
    s->available=cfg->interfaces;
    unsigned n=usb_word(s->data+2);
    if(f.cls==USB_STORAGE){
        if(cfg->count){
            s->bot=xpage(s->host,1);
            s->bulk_in=f.in;s->bulk_out=f.out;
            unsigned add=0;
            if(!s->bot||!usb_host_stage(s,&add,s->data+f.in_offset,n-f.in_offset,0)||
               !usb_host_stage(s,&add,s->data+f.out_offset,n-f.out_offset,0)){
                usb_host_discard(s,add);return 0;
            }
            if(!usb_host_commit(s,add))return 0;
        }else if(!usb_host_pair(s,f,(UsbInterface){0},1))return 0;
        usb_claim(&s->available,f.number);
    }
    if(!usb_host_setup(s,(UsbSetup){0,9,value,0,0})||s->retiring)return 0;
    if(s->data[4]>1||cfg->count){
        s->tree=xpage(NULL,1);
        if(s->tree)cp(s->tree,s->data,n);
    }
    int ready=cfg->count&&xhid(s,cfg);
    if(!s->retiring&&(cfg->audio[0].alt||cfg->audio[1].alt)&&ua_bind(s,cfg->audio)){
        ready=1;
        usb_claim(&s->available,cfg->control);
        for(unsigned i=0;i<2;i++)if(cfg->audio[i].alt)usb_claim(&s->available,cfg->audio[i].iface);
    }
    if(s->tree){
        if(usb_remaining(&s->available,s->tree)){
            if(usb_class_find(usb_class_id(s)))usb_class_wake(s);
        }else{pages_put((UINTN)s->tree);s->tree=NULL;}
    }
    if(f.cls==USB_STORAGE){
        s->storage_probe=1;s->probe_due=ticks()+ticks_ms(50);
        return 0;
    }
    return ready;
}

static __attribute__((cold)) void usb_online(Device *base,Device *head,unsigned first){
    if(xhosts||usb_closing)return;
#ifdef BOARD_EHCI
    eh_start();
#endif
#ifdef BOARD_OHCI
    ohci_start();
#endif
    unsigned n=0;
    for(Device *d=head;d;d=pci_next(d))if((d->class_rev>>8)==0x0c0330)n++;
    if(!n)return;
    xhosts=xpage(NULL,(n*sizeof(*xhosts)+4095)/4096);
    if(!xhosts)return;
    for(Device *d=head;d;d=pci_next(d)){
        if((d->class_rev>>8)!=0x0c0330)continue;
        XHost *hc=xhosts+xhost_count++;
        hc->dev=d;hc->controller=first+(unsigned)(d-base);hc->state=X_DISCOVERED;
    }
    usb_starting=n;
    // io_submit prepends tasks. Queue in reverse PCI order for cold boot.
    while(n){
        XHost *hc=xhosts+--n;
        if(!io_park)xonline(hc);
        else if(!task_start(&hc->task,hc,xonline_run)){
            hc->state=X_STOPPED;usb_starting--;
        }
    }
}
