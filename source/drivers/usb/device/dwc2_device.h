// DWC2 peripheral role. EP0 uses separate cache lines for OUT, IN and request data.
#include "dwc2_endpoint.h"

static void dwc_ep0(unsigned reg,unsigned bytes){
    int out=reg==DWC_OUT;
    usb_write(reg+16,(out?1u<<29:0)|(1u<<19)|bytes);
    usb_write(reg+20,dwc_dma(out?packet:packet+64,out?64:bytes,out));
    usb_write(reg,DWC_RUN|DWC_ACTIVE|DWC_CNAK);
}
static void dwc_clear_control(void){
    dwc.pending=dwc.tx=dwc.rx=dwc.zlp=udc.action=udc.test=0;
}
static void dwc_stall(void){
    dwc_clear_control();
    usb_write(DWC_IN,DWC_ACTIVE|DWC_STALL);
    dwc_ep0(DWC_OUT,8);
}
static void dwc_send(void){
    unsigned n=dwc.tx>64?64:dwc.tx;
    if(n){
        memcpy(packet+64,udc.reply,n);
        if(udc.other&&n>=2)packet[65]=7;
        udc.other=0;udc.reply+=n;dwc.tx-=n;
    }else dwc.zlp=0;
    dwc_ep0(DWC_IN,n);
}
static void dwc_reply(unsigned n){
    if(n>udc.setup.length)n=udc.setup.length;
    dwc.tx=n;dwc.zlp=n<udc.setup.length&&!(n&63)&&(udc.setup.type&128);
    dwc_ep0(DWC_OUT,(udc.setup.type&128)&&udc.setup.length?64:8);
    dwc_send();
}
static void dwc_close(unsigned bits){
    dwc.mask&=~bits;dwc.iso&=~bits;
    for(;bits;bits&=bits-1){
        unsigned i=__builtin_ctz(bits);
        usb_write(dwc_reg(i),0);usb_write(dwc_reg(i)+8,~0u);
        udc.ep[i]=(UsbDeviceEndpoint){.data=udc.ep[i].data};
        usb_queue_retire(&udc.returns,&udc.queue[i],USB_DEV_CANCELLED,0);
    }
}
static void dwc_open(unsigned bits){
    dwc.mask|=bits;
    for(;bits;bits&=bits-1){
        unsigned i=__builtin_ctz(bits);
        UsbDeviceEndpoint *ep=&udc.ep[i];
        unsigned ctl=DWC_ACTIVE|DWC_SNAK|ep->size|(ep->type<<18);
        if(i<16)ctl|=dwc.fifo[i]<<22;
        if(ep->type==USB_PIPE_ISO)dwc.iso|=1u<<i;
        else ctl|=DWC_DATA0;
        usb_write(dwc_reg(i)+8,~0u);
        usb_write(dwc_reg(i),ctl);
    }
}
static void dwc_apply(void){
    unsigned x=udc.setup.index,v=udc.setup.value,action=udc.action;
    unsigned affected=dwc.pending;
    dwc.pending=0;
    if(action==USB_APPLY_HALT){
        if(!dwc_halt(x,udc.setup.request==3)){dwc_stall();return;}
    }else{
        dwc_close(affected);
        dwc_open(usb_select(&udc));
        usb_write(DWC_ENABLE,dwc.mask);
        if(action==USB_APPLY_CONFIG)usb_notify(&udc,USB_DEV_CONFIG,v,0);
        else usb_notify(&udc,USB_DEV_INTERFACE,x,v);
    }
    udc.action=0;
    dwc_reply(0);
}
static void dwc_request(void){
    int n=usb_request(&udc,packet+128);
    if(n<0){dwc_stall();return;}
    if(udc.action){
        // Hold EP0 status until the affected DMA and IN FIFO flushes finish.
        unsigned x=udc.setup.index;
        dwc.pending=udc.action==USB_APPLY_CONFIG?dwc.mask&~DWC_EP0:
                    udc.action==USB_APPLY_ALT?udc.endpoints[x]:1u<<usb_slot(x);
        for(unsigned bits=dwc.pending;bits;bits&=bits-1)dwc_stop(__builtin_ctz(bits));
        return;
    }
    if(!udc.setup.type&&udc.setup.request==5)
        dwc_update(DWC_CFG,127u<<4,udc.port.address<<4);
    dwc_reply(n);
}
static void dwc_out(unsigned flags){
    dwc_dma_complete(packet,64);
    if(flags&DWC_SETUP){
        dwc_clear_control();
        udc.setup=(UsbSetup){packet[0],packet[1],usb_word(packet+2),usb_word(packet+4),usb_word(packet+6)};
        if(!(udc.setup.type&128)&&udc.setup.length){
            if((!(udc.setup.type&0x60)&&udc.setup.request!=7)||!udc.profile.control||
               udc.setup.length>udc.port.caps.max_control)
                dwc_stall();
            else{dwc.rx=udc.setup.length;dwc_ep0(DWC_OUT,64);}
            return;
        }
        dwc_request();
    }else if(flags&DWC_DONE){
        if(!dwc.rx){dwc_ep0(DWC_OUT,8);return;}
        unsigned n=64-(usb_read(DWC_OUT+16)&127);
        if(n>dwc.rx||(n<64&&n!=dwc.rx)){dwc_stall();return;}
        memcpy(packet+128+(udc.setup.length-dwc.rx),packet,n);
        dwc.rx-=n;
        if(dwc.rx)dwc_ep0(DWC_OUT,64);
        else dwc_request();
    }
}
static void dwc_bus_reset(void){
    udc.port.address=udc.port.configured=udc.port.suspended=udc.port.wakeup=0;
    udc.config=0;udc.port.high=0;
    dwc_clear_control();
    dwc.stopping=dwc.errors=dwc.disabling=dwc.flush=0;
    dwc.check=dwc.timeout=dwc.pulse=usb.due=0;
    usb_write(DWC_CFG,(1u<<18)|(udc.port.caps.high_speed?0:3));
    usb_write(DWC_ENABLE,DWC_EP0);
    dwc_close(dwc.mask&~DWC_EP0);
    dwc.mask=DWC_EP0;
    usb_write(DWC_IN+8,~0u);usb_write(DWC_OUT+8,~0u);
    usb_write(DWC_IN_MASK,DWC_EP_EVENTS);usb_write(DWC_OUT_MASK,DWC_EP_EVENTS);
    usb_write(DWC_IN,DWC_ACTIVE);
    dwc_ep0(DWC_OUT,8);
}
static int dwc_connect(int on){
    if(usb.phase!=DWC_READY||!udc.profile.device||!!on==udc.port.connected)return 0;
    if(!on){
        if(udc.returns.first)return 0;
        for(unsigned i=1;i<32;i++)if(udc.ep[i].busy)return 0;
        usb_write(DWC_MASK,0);usb_write(DWC_CTL,DWC_DISCONNECT);
        udc.port.connected=0;dwc_bus_reset();
        usb_notify(&udc,USB_DEV_DETACH,0,0);
    }else{
        if(!gic_route(hw.usb_irq,1))return 0;
        udc.port.connected=1;
        usb_write(DWC_STATUS,~0u);dwc_bus_reset();
        usb_write(DWC_MASK,DWC_EVENTS);
        usb_write(DWC_AHB,(1u<<5)|1);
        usb_write(DWC_CTL,(1u<<10)|(1u<<8));
    }
    return 1;
}
static int dwc_wake(void){
    uint64_t now=arm_ticks();
    if(!udc.port.connected||!udc.port.suspended||!udc.port.wakeup||dwc.pulse||now-dwc.sleep<hz/200)return 0;
    dwc_update(DWC_CTL,0,1);
    dwc.pulse=now+hz/500;dwc_alarm();return 1;
}
static void dwc_device_start(void){
    unsigned caps=usb_read(0x48);
    if((caps&7)>4||((caps>>3)&3)!=2)return;
    usb_write(DWC_MASK,0);usb_write(DWC_AHB,0);
    if(!(usb_read(DWC_STATUS)&1))usb_write(DWC_CTL,DWC_DISCONNECT);
    dwc_update(DWC_USB,1u<<29,1u<<30);
    usb_schedule(DWC_ROLE,100000);
}
static void dwc_ready(void){
    static uint8_t id[]={18,1,0,2,0,0,0,64,0,0,0,0,0,1,0,0,0,1};
    static const uint8_t cfg[]={9,2,18,0,1,1,0,0xc0,0,9,4,0,0,0,0xff,0,0,0};
    static const UsbDescriptor tree={cfg,sizeof cfg};
    usb_write(DWC_CTL,DWC_DISCONNECT);
    usb_write(DWC_AHB,1u<<5);
    udc.port=(UsbDevicePort){.caps=dwc_caps(),.configure=dwc_configure,.connect=dwc_connect,
        .endpoint=dwc_endpoint,.submit=dwc_submit,.enqueue=dwc_enqueue,.frame=dwc_frame,.cancel=dwc_cancel,.halt=dwc_halt,.wake=dwc_wake};
    if(!usb_device_register(&udc.port))return;
    usb.phase=DWC_READY;
    arm_device[dwc2_controller].driver="DWC2 device";
    arm_log("DWC2 device ready\n");
    if(!hw.usb_vid)return;
    id[8]=hw.usb_vid;id[9]=hw.usb_vid>>8;id[10]=hw.usb_pid;id[11]=hw.usb_pid>>8;
    if(dwc_configure(&(UsbDeviceProfile){.device=id,.full=&tree,.high=&tree,.count=1}))dwc_connect(1);
}
static void dwc_endpoints(unsigned status){
    unsigned bits=usb_read(DWC_DAINT)&dwc.mask;
    unsigned missed=dwc.iso&((status&DWC_MISS_IN?DWC_IN_BITS:0)|(status&DWC_MISS_OUT?DWC_OUT_BITS:0));
    while(bits){
        unsigned i=__builtin_ctz(bits);
        bits&=bits-1;
        unsigned flags=dwc_ack(dwc_reg(i)+8);
        if(flags&DWC_EP_EVENTS)missed&=~(1u<<i); // completion may immediately rearm the endpoint
        if(i==16)dwc_out(flags);
        else if(!i){
            if(flags&12)dwc_stall();
            else if(!(flags&DWC_DONE))continue;
            else if(udc.test){
                dwc_update(DWC_CTL,7u<<4,udc.test<<4);
                udc.test=0;
            }
            else if(dwc.tx||dwc.zlp)dwc_send();
        }else dwc_transfer(i,flags);
    }
    for(;missed;missed&=missed-1){
        unsigned i=__builtin_ctz(missed);
        if(dwc_stop(i))dwc.errors|=1u<<i;
    }
}
static void dwc_events(uint64_t now){
    unsigned status=usb_read(DWC_STATUS)&(DWC_EVENTS|DWC_NAK);
    usb_write(DWC_STATUS,status&~(DWC_IN_IRQ|DWC_OUT_IRQ|DWC_NAK));
    if((status&DWC_OTG)&&(dwc_ack(4)&4))status|=DWC_LOST;
    if(status&(DWC_BUS_RESET|DWC_LOST)){
        usb_write(DWC_CTL,(1u<<10)|(1u<<8));
        dwc_bus_reset();
        usb_notify(&udc,status&DWC_LOST?USB_DEV_DETACH:USB_DEV_RESET,0,0);
        return;
    }
    if(status&DWC_ENUM){
        udc.port.high=udc.port.caps.high_speed&&!(usb_read(DWC_SPEED)&6);
        usb_notify(&udc,USB_DEV_SPEED,0,udc.port.high);
    }
    if(status&DWC_SUSPEND){
        udc.port.suspended=1;dwc.sleep=now;usb_notify(&udc,USB_DEV_SUSPEND,0,0);
    }
    if(status&DWC_WAKE){
        udc.port.suspended=0;usb_notify(&udc,USB_DEV_RESUME,0,0);
    }
    if(status&(DWC_IN_IRQ|DWC_OUT_IRQ|DWC_MISS_IN|DWC_MISS_OUT))dwc_endpoints(status);
    if(status&DWC_NAK)
        for(unsigned out=dwc.stopping&DWC_OUT_BITS;out;out&=out-1)dwc_disable(__builtin_ctz(out));
}
static void dwc_device_step(unsigned irq){
    if(usb.phase!=DWC_READY){
        unsigned phase=usb.phase,reset=usb_read(DWC_RST);
        usb.phase=OFF;usb.due=0;
        if((usb_read(DWC_STATUS)&1)||!(reset&(1u<<31))||(reset&1)){
            arm_log("DWC2 peripheral unavailable\n");return;
        }
        if(phase==DWC_ROLE){usb_write(DWC_RST,1);usb_schedule(DWC_RESET,10000);}
        else if(phase==DWC_RESET)dwc_ready();
        return;
    }
    if(!udc.port.connected)return;
    uint64_t now=arm_ticks();
    if(irq)dwc_events(now);
    if(dwc.flush)dwc_flush(now);
    if(udc.action&&!(dwc.pending&dwc.stopping))dwc_apply();
    if(dwc.pulse&&now>=dwc.pulse){
        dwc.pulse=0;dwc_update(DWC_CTL,1,0);
    }
    if(dwc.timeout&&now>=dwc.timeout){
        usb_write(DWC_MASK,0);usb_write(DWC_CTL,DWC_DISCONNECT);
        usb_device_unregister(&udc.port);
        usb.due=0;usb.phase=OFF;
        arm_device[dwc2_controller].driver="DWC2 unavailable";
        udc.port.connected=0;
        arm_log("DWC2 endpoint stop timeout\n");
        usb_notify(&udc,USB_DEV_ERROR,0,0);return;
    }
    dwc_alarm();
    if(irq&&udc.port.connected)usb_write(DWC_MASK,DWC_EVENTS|((dwc.stopping&~dwc.disabling)>>16?DWC_NAK:0));
}
