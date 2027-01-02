// IRQ only masks the producer. Consume a bounded batch before doorbells
// so old transfer events cannot retire a replacement request.
static inline int d3_irq(unsigned id){
    if(!d3.routed||id!=d3_port.irq)return d3_vbus_irq(id);
    if(d3.phase!=D3_LIVE)return 1;
    d3_write(D3_SIZE,D3_RING|(1u<<31));
    d3.irq=1;
    return 1;
}
static void d3_bus(unsigned event,unsigned link){
    switch(event){
    case 0:d3_stop(0);break;
    case 1:
        d3_write(D3_EVENTS,d3_read(D3_EVENTS)&~8u);
        d3_write(D3_CFG,d3_read(D3_CFG)&~0x3f8u);
        d3.stop|=d3.active;
        d3.changing=d3.active;d3.reset=1;
        d3.modify=d3.setup_pending=0;
        d3f.port.super=d3f.port.high=0;
        d3f.port.isoch_delay=0;memset(d3f.port.sel,0,sizeof d3f.port.sel);
        d3.opening=d3.applying=d3.allocating=d3.stall=d3.halt=d3.status=0;
        d3f.port.address=d3f.port.configured=d3f.port.suspended=d3f.port.wakeup=0;
        d3f.config=NULL;d3f.action=d3f.test=0;
        break;
    case 2:{
        unsigned speed=d3_read(D3_STATUS)&7;
        if(speed>1&&speed!=3&&!(speed==4&&d3f.profile.super)){d3_stop(1);break;}
        d3f.port.super=speed==4;d3f.port.high=!speed;
        d3.mps=d3f.port.super?512:64;
        d3.modify=3; // reconfigure both EP0 directions at negotiated speed
        break;
    }
    case 6:
        if(link!=3||d3f.port.suspended)break;
        d3.sleep=arm_ticks();d3f.port.suspended=1;
        usb_notify(&d3f,USB_DEV_SUSPEND,0,0);
        break;
    case 3:case 4:
        if(!d3f.port.suspended||(event==3&&link))break;
        d3_write(D3_EVENTS,d3_read(D3_EVENTS)&~8u);
        d3f.port.suspended=0;
        usb_notify(&d3f,USB_DEV_RESUME,0,0);
        break;
    case 9:case 11:d3_stop(1);break;
    }
}
static void d3_event(unsigned e){
    if(e&1){
        if((e&255)==1)d3_bus(e>>8&15,e>>16&15);
        else d3_stop(1);
        return;
    }
    unsigned n=e>>1&31,kind=e>>6&15,status=e>>12&15;
    if(kind==7){
        if(!d3.cmd||n!=d3.phys||(e>>24&15)!=d3.cmd)d3_stop(1);
        else d3_command_done(status);
        return;
    }
    if(n>=2&&d3f.ep[d3_slot(n)].type==USB_PIPE_ISO){
        d3_iso_event(n,kind,status,e>>16);
        return;
    }
    if(kind==3&&n<2){
        if(status==2&&(d3.stage==D3_WAIT||d3.stage==D3_DEFER||d3.setup_pending))d3.status=n+1;
        if(status==1&&d3.stage==D3_DATA&&d3.dir!=n)d3.stage=D3_REJECT;
        return;
    }
    if(kind!=1||!d3.index[n])return;
    if(d3.cmd==D3_END&&d3.phys==n)return; // END command owns retirement
    unsigned i=d3_slot(n),bit=1u<<i;
    volatile D3Trb *trb=d3_trb(n);
    unsigned residual=trb->size&0xffffff,code=trb->size>>28;
    if((trb->control&1)||(status&1)){d3_stop(1);return;}
    d3.index[n]=0;
    if(n<2){
        if(d3.stage==D3_SETUP)d3.status=0;
        // SETUP can arrive in the same interrupt batch as ConnectDone.
        if(!n&&d3.stage==D3_SETUP&&!code&&!residual&&(d3.reset||d3.modify))d3.setup_pending=1;
        else if(code||d3.reset)d3.stage=D3_REJECT;
        else d3_control_done(n,residual);
        return;
    }
    UsbTransfer *r=d3f.queue[i].head;
    unsigned bytes=r?r->bytes:d3.direct[i];
    if(d3.stop&bit)d3_retire(i,USB_DEV_CANCELLED,0);
    else if(residual>bytes||code||(d3f.ep[i].type!=USB_PIPE_BULK&&bytes-residual>d3f.ep[i].payload))
        d3_retire(i,USB_DEV_ERROR,0);
    else d3_retire(i,USB_DEV_COMPLETE,bytes-residual);
}
static void d3_drain(void){
    unsigned count=d3_read(D3_COUNT)&65535;
    if((count&3)||count>D3_RING){d3_stop(1);return;}
    dma_acquire();
    unsigned bytes=count>64?64:count;
    for(unsigned j=0;j<bytes&&d3.phase==D3_LIVE;j+=4){
        unsigned e=d3.page->events[d3.head];
        d3.head=(d3.head+1)%(D3_RING/4);
        d3_event(e);
    }
    if(d3.phase!=D3_LIVE)return;
    if(bytes)d3_write(D3_COUNT,bytes);
    if(count==bytes){
        d3.irq=0;
        d3_write(D3_SIZE,D3_RING);
    }
}
static void d3_end(unsigned n){
    d3_command(n,D3_END|D3_FORCE|((unsigned)d3.index[n]<<16),0,0);
}
static int d3_next(void){
    if(d3.phase==D3_BOOT){d3_boot();return 1;}
    if(d3.stop||d3.drain){
        unsigned i=__builtin_ctz(d3.stop|d3.drain),n=d3_phys(i);
        if(d3.index[n])d3_end(n);
        else d3_release(i);
    }else if(d3.reset){
        if(d3.stage!=D3_SETUP&&(d3.index[0]||d3.index[1])){
            d3_end(!!d3.index[1]);return 1;
        }
        d3.enabled=3;d3_close(d3.active);
        d3.resources=d3.reset=d3.changing=0;
        d3.stage=D3_SETUP;
        usb_notify(&d3f,USB_DEV_RESET,0,0);
    }else if(d3.modify){
        if(--d3.modify)d3_config_ep(2-d3.modify);
        else usb_notify(&d3f,USB_DEV_SPEED,0,d3f.port.super?2:d3f.port.high);
    }else if(d3.setup_pending){
        d3.setup_pending=0;
        d3_control_done(0,0);
    }else if(d3.stall){
        unsigned i=__builtin_ctz(d3.stall);
        unsigned cmd=d3.halt&(1u<<i)?D3_STALL:D3_CLEAR;
        if(cmd==D3_CLEAR&&i<16&&d3f.port.super){
            unsigned ip=d3_read(0xc120);
            if((ip>>16)!=0x5533||ip>=0x5533260a)cmd|=1u<<11; // clear pending IN
        }
        d3_command(d3_phys(i),cmd,0,0);
    }else if(d3f.action)d3_apply();
    else if(d3.stage==D3_REJECT){
        if(d3.index[0]||d3.index[1])d3_end(!!d3.index[1]);
        else{d3.stage=D3_SETUP;d3_command(0,D3_STALL,0,0);}
    }else if(d3.stage==D3_SETUP&&!d3.index[0]){
        d3_transfer(0,D3_SETUP,d3.page->control,8);
    }else if(d3.stage==D3_DATA&&!d3.index[d3.dir]){
        d3_transfer(d3.dir,D3_DATA,d3.page->control,d3.length);
    }else if(d3.stage==D3_WAIT&&d3.status){
        unsigned in=!d3f.setup.length||!(d3f.setup.type&128);
        if(d3.status!=in+1)d3.stage=D3_REJECT;
        else{
            d3.stage=d3f.setup.length?D3_STATUS3:D3_STATUS2;
            d3_transfer(in,d3.stage,d3.page->control,0);
        }
        d3.status=0;
    }else if(d3.ready&&!d3f.port.suspended){
        unsigned i=__builtin_ctz(d3.ready);
        UsbTransfer *r=d3f.queue[i].head;
        d3.ready&=~(1u<<i);
        if(d3f.ep[i].type==USB_PIPE_ISO)d3_iso_arm(i,d3_phys(i));
        else d3_transfer(d3_phys(i),1,r?r->data:d3f.ep[i].data,r?r->bytes:d3.direct[i]);
    }else return 0;
    return 1;
}
static inline int d3_pending(void){return d3.irq||d3.kick||d3f.returns.first||d3_vbus_pending();}
static void d3_service(void){
    d3.kick=0;
    if(d3_vbus_pending()){
        unsigned edges=d3_vbus_take();
        int powered=d3_session();
        if(!powered||(edges&VBUS_FALL))d3_unplug();
        session.rise=powered&&session.armed&&
            (d3.phase==D3_IDLE||d3.phase==D3_STOPPING||session.cancel);
    }
    if(d3.irq)d3_drain();
    if(d3.due&&arm_ticks()>=d3.due){
        if(d3.phase==D3_STOPPING)d3_detach();
        else if(d3.phase==D3_RESETTING){
            if(d3_read(D3_CTL)&D3_RESET)d3_stop(1);
            else if(session.cancel||!d3_session())d3_stop(0);
            else d3_prepare();
            session.cancel=0;
        }
        else if(d3.phase==D3_BOOT)d3_command_done(0);
        else if(!d3.irq)d3_stop(1);
    }
    unsigned budget=12;
    while(budget&&!d3.cmd&&!d3.irq&&(d3.phase==D3_LIVE||d3.phase==D3_BOOT)&&d3_next())budget--;
    if(!budget&&!d3.cmd)d3.kick=1;
    // A fast replug waits for hardware halt and all old DMA callbacks.
    if(!usb_dispatch(&d3f.returns)&&session.rise&&d3.phase==D3_IDLE){
        session.rise=0;
        if(d3_session()&&!d3_begin()){
            session.armed=0;
            usb_notify(&d3f,USB_DEV_ERROR,0,0);
        }
    }
}
