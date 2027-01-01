// Bootstrap commands precede Run/Stop and have no event producer. Read
// once, then allow one delayed completion. Live commands use command IOC.
static void d3_release(unsigned i){
    unsigned bit=1u<<i;
    int error=d3.errors&bit;
    if(d3f.ep[i].type==USB_PIPE_ISO){
        // END on an empty stream retires the resource, not any request
        // queued by the last completion callback while END was pending.
        memset(&d3.stream[i],0,sizeof *d3.stream);
        d3.drain&=~bit;
        d3.errors&=~bit;
        if(!(d3.stop&bit))return;
    }
    d3_retire(i,error?USB_DEV_ERROR:USB_DEV_CANCELLED,0);
}
static void d3_command_done(unsigned status){
    unsigned n=d3.phys,cmd=d3.cmd,v=d3_read(D3_EP+n*16+12);
    if((v&D3_ACTIVE)||(v&15)!=cmd){d3_stop(1);return;}
    d3.cmd=0;d3.due=0;
    unsigned result=(v>>12)&15;
    if(status||result){
        // Bus expiry is local to one periodic start. Fence an assigned
        // transfer resource before returning its queue to the function.
        unsigned i=d3_slot(n),bit=1u<<i;
        if(n>=2&&cmd==D3_START&&d3f.ep[i].type==USB_PIPE_ISO&&
           (!status||status==2)&&(!result||result==2)){
            d3.index[n]=(v>>16)&127;
            d3.stop|=bit;d3.errors|=bit;
        }else d3_stop(1);
        return;
    }
    if(cmd==D3_START){
        d3.index[n]=(v>>16)&127;
        if(!d3.index[n])d3_stop(1);
    }else if(cmd==D3_END){
        d3.index[n]=0;
        if(n>=2)d3_release(d3_slot(n));
    }else if(n>=2&&(cmd==D3_CLEAR||cmd==D3_STALL)){
        unsigned i=d3_slot(n),on=cmd==D3_STALL;
        d3f.ep[i].halted=on;
        d3.stall&=~(1u<<i);
        usb_notify(&d3f,USB_DEV_HALT,usb_address(i),on);
    }
}
static void d3_command(unsigned n,unsigned cmd,unsigned a,unsigned b){
    unsigned r=D3_EP+n*16;
    d3.cmd=cmd&15;d3.phys=n;
    d3_write(r,0);d3_write(r+4,b);d3_write(r+8,a);
    dma_release();
    d3_write(r+12,cmd|D3_ACTIVE|(d3.phase==D3_LIVE?D3_IOC:0));
    if(d3.phase==D3_LIVE)d3.due=arm_ticks()+hz/100;
    else if(d3_read(r+12)&D3_ACTIVE)d3.due=arm_ticks()+hz/1000;
    else d3_command_done(0);
}
static void d3_config_ep(unsigned n){
    unsigned size=d3.mps,type=0,interval=0,attr=0;
    if(n>=2){
        UsbDeviceEndpoint *ep=&d3f.ep[d3_slot(n)];
        type=ep->type;size=ep->size;
        if(d3f.port.super)attr=(unsigned)ep->burst<<22;
        if(type==USB_PIPE_INTERRUPT||type==USB_PIPE_ISO)interval=ep->interval>14?13:ep->interval-1;
        if(type==USB_PIPE_ISO)memset(&d3.stream[d3_slot(n)],0,sizeof *d3.stream);
    }
    if(n<2&&d3.phase==D3_LIVE)attr=1u<<31; // modify without resetting EP0
    unsigned events=256; // XferComplete
    if(n<2||type==USB_PIPE_ISO)events|=1024; // XferNotReady
    if(type==USB_PIPE_ISO)events|=512; // XferInProgress for each service interval
    d3_command(n,D3_CONFIG,attr|(type<<1)|(size<<3)|((n&1?n/2:0)<<17),
               (n<<25)|(interval<<16)|events);
}
static volatile D3Trb *d3_trb(unsigned n){
    // EP0 IN has a second adjacent TRB. OUT and non-control never chain.
    return &d3.page->trb[n==1?31:n?n-1:0];
}
static void d3_transfer(unsigned n,unsigned kind,void *data,unsigned bytes){
    volatile D3Trb *trb=d3_trb(n);
    uintptr_t p=(uintptr_t)data;
    unsigned ctl=kind<<4;
    if(kind==D3_DATA&&d3.zlp){
        trb[1]=(D3Trb){p,p>>32,0,ctl|0x803};
        ctl|=5; // chain to terminating packet
    }else ctl|=0x803; // last, interrupt on completion, hardware owned
    *trb=(D3Trb){p,p>>32,bytes,ctl};
    d3_command(n,D3_START,(uintptr_t)trb>>32,(uintptr_t)trb);
}
static void d3_prepare(void){
    if(d3_read(D3_CTL)&D3_RESET){d3_stop(1);return;}
    d3.phase=D3_BOOT;d3.due=0;
    memset(d3.page,0,sizeof *d3.page);
    d3_write(0xc200,d3_read(0xc200)&~(1u<<6)); // keep USB2 PHY awake for commands
    d3_write(D3_EVENT,(uintptr_t)d3.page);
    d3_write(D3_EVENT+4,(uintptr_t)d3.page>>32);
    d3_write(D3_SIZE,D3_RING);
    d3.mps=d3f.profile.super?512:64;
    // Keep USB2 LPM disabled, in line with the advertised BOS.
    d3_write(D3_CFG,(d3_read(D3_CFG)&~(0x3ffu|(1u<<22)))|(d3f.profile.super?4:0));
    d3_write(D3_EVENTS,0xa57); // disconnect, reset, speed, wake, suspend, error, overflow
}
static void d3_boot(void){
    switch(d3.boot++){
    case 0:d3_command(0,D3_NEW,0,0);break;
    case 1:d3_config_ep(0);break;
    case 2:d3_command(0,D3_RESOURCE,1,0);break;
    case 3:d3_config_ep(1);break;
    case 4:d3_command(1,D3_RESOURCE,1,0);break;
    case 5:
        d3.enabled=3;d3_write(D3_ENABLE,3);
        d3.stage=D3_SETUP;
        d3_transfer(0,D3_SETUP,d3.page->control,8);
        break;
    default:
        d3.phase=D3_LIVE;d3f.port.connected=1;
        d3_write(D3_CTL,D3_RUN);
        break;
    }
}
