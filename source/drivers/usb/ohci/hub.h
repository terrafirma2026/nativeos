// One topology task per OHCI bus serializes reset through SET_ADDRESS.
// While the task is parked the interrupt schedule still serves siblings.
static int oh_port_status(OhHost *h,OhDevice *s,unsigned j,uint32_t *st){
    h->ep0=s->ep0;
    return s->roles&&hub_read((UsbHub){h,oh_control,h->data,0},j,st)&&s->roles;
}
static int oh_hub_changed(void *ctx){
    OhDevice *s=ctx;
    if(!s->roles)return IO_FAILED;
    return s->changes&s->reset?IO_DONE:IO_PENDING;
}
static int oh_hub_port(OhHost *h,OhDevice *s,unsigned i,unsigned j){
    uint32_t st;
    if(!oh_port_status(h,s,j,&st))return 0;
    if(!j)return 1;
    unsigned route=usb_child(s->route,j);
    if(!route)return 0;
    unsigned initial=s->initial&(1u<<j);
    s->initial&=~(1u<<j);
    int present=0;
    for(unsigned k=0;k<h->used;k++){
        OhDevice *child=h->dev[k];
        if(child&&child->root==s->root&&child->route==route){present=1;break;}
    }
    if(present){
        if((st&0x1000b)==3)return 1;
        oh_branch(h,s->root,route,1);
    }
    // Disabling an unsupported device can raise C_PORT_ENABLE. Only a
    // new connection, initial scan or loss of an active child needs reset.
    if((st&9)!=1||(!present&&!initial&&!(st&0x10000)))return 1;
    io_delay(ticks_ms(100));
    if(!oh_port_status(h,s,j,&st))return 0;
    if(st&0x10000){s->initial|=1u<<j;s->changes|=1u<<j;return 1;}
    if((st&9)!=1)return 1;
    if(!oh_control(h,(UsbSetup){0x23,3,4,j,0}))return 0;
    // The hub latches C_PORT_RESET. Arm its interrupt pipe even during
    // initial discovery. A bitmap for a sibling stays queued for oh_hub.
    s->reset=1u<<j;
    uint64_t end=ticks()+ticks_ms(100);
    do{
        s->changes&=~s->reset;
        oh_post(oh_pipe(h,i),s->input);
        int rc=park_on(oh_hub_changed,s,h,end,INT64_MAX,&h->wake);
        if(rc!=IO_DONE&&rc!=IO_TIMEOUT)return 0;
        s->changes&=~s->reset;
        if(!oh_port_status(h,s,j,&st))return 0;
        if(rc==IO_TIMEOUT||s->changes)break;
    }while((st&0x10019)==17&&tick_before(ticks(),end));
    s->reset=0;
    if(st&0x10000){s->initial|=1u<<j;s->changes|=1u<<j;return 1;}
    if((st&27)==3){
        io_delay(ticks_ms(10));
        if(s->roles&&oh_identify(h,route,(st>>9)&1))return 1;
    }
    // A failed probe may have left the device listening at address zero.
    // Disable the port before any other device can be reset on this bus.
    h->ep0=s->ep0;
    return !(st&1)||(s->roles&&oh_control(h,(UsbSetup){0x23,1,1,j,0}));
}
static void oh_hub(OhHost *h,OhDevice *s,unsigned i){
    unsigned j=__builtin_ctz(s->changes);
    s->changes&=s->changes-1;
    if(!oh_hub_port(h,s,i,j)){
        oh_branch(h,s->root,s->route,0);
        return;
    }
    if(s->changes)oh_ready(h,i);
    else if(s->roles)oh_post(oh_pipe(h,i),s->input);
}
