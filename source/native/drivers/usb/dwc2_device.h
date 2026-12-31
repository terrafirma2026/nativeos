// DWC2 peripheral role. EP0 uses separate cache lines for OUT, IN and request data.
#include "dwc2_endpoint.h"

static void dwc_receive(unsigned bytes){
    usb_write(DWC_OUT+16,(1u<<29)|(1u<<19)|bytes);
    usb_write(DWC_OUT+20,dwc_dma(packet,64,1));
    usb_write(DWC_OUT,DWC_RUN|DWC_ACTIVE|DWC_CNAK);
}
static void dwc_stall(void){
    dwc.pending=dwc.length=dwc.received=dwc.zlp=0;
    usb_write(DWC_IN,DWC_ACTIVE|DWC_STALL);
    dwc_receive(8);
}
static void dwc_send(void){
    unsigned n=dwc.length-dwc.sent;
    if(n>64)n=64;
    if(n)memcpy(packet+64,udc.reply+dwc.sent,n);
    if(!dwc.sent&&udc.other&&n>=2)packet[65]=7;
    if(!n)dwc.zlp=0;
    dwc.sent+=n;
    usb_write(DWC_IN+16,(1u<<19)|n);
    usb_write(DWC_IN+20,dwc_dma(packet+64,n,0));
    usb_write(DWC_IN,DWC_RUN|DWC_ACTIVE|DWC_CNAK);
}
static void dwc_reply(unsigned n){
    if(n>udc.setup.length)n=udc.setup.length;
    dwc.sent=0;dwc.length=n;dwc.zlp=n<udc.setup.length&&!(n&63)&&(udc.setup.type&128);
    dwc_receive((udc.setup.type&128)&&udc.setup.length?64:8);
    dwc_send();
}
static void dwc_clear_ep(unsigned i){
    udc.ep[i]=(UsbDeviceEndpoint){.data=udc.ep[i].data};
    dwc.mask&=~(1u<<i);dwc.iso&=~(1u<<i);
}
static void dwc_open(unsigned iface,unsigned alt){
    usb_select(&udc,iface,alt);
    for(unsigned i=1;i<32;i++){
        UsbDeviceEndpoint *ep=&udc.ep[i];
        if(!ep->size||udc.owner[i]!=iface)continue;
        unsigned ctl=DWC_ACTIVE|DWC_SNAK|ep->size|(ep->type<<18);
        if(i<16)ctl|=dwc.fifo[i]<<22;
        if(ep->type==USB_PIPE_ISO)dwc.iso|=1u<<i;
        else ctl|=DWC_DATA0;
        usb_write(dwc_reg(i)+8,~0u);
        usb_write(dwc_reg(i),ctl);
        dwc.mask|=1u<<i;
    }
}
// Reconfiguration only retires the affected interface. Keep EP0 status pending
// until DMA stops and any outstanding IN FIFO has been flushed.
static void dwc_apply(void){
    unsigned x=udc.setup.index,v=udc.setup.value,action=udc.action;
    unsigned affected=dwc.mask&~0x10001u;
    if(action==USB_APPLY_HALT)affected=1u<<usb_slot(x);
    unsigned busy=0;
    for(unsigned bits=affected;bits;bits&=bits-1){
        unsigned i=__builtin_ctz(bits);
        if(action==USB_APPLY_ALT&&udc.owner[i]!=x){affected&=~(1u<<i);continue;}
        if(udc.ep[i].busy){dwc_cancel(usb_address(i));busy=1;}
    }
    dwc.pending=busy?affected:0;
    if(busy)return;
    if(action==USB_APPLY_HALT){
        if(!dwc_halt(x,udc.setup.request==3)){dwc_stall();return;}
    }else{
        while(affected){
            unsigned i=__builtin_ctz(affected);
            affected&=affected-1;
            usb_write(dwc_reg(i),0);dwc_clear_ep(i);
        }
        if(action==USB_APPLY_CONFIG){
            udc.port.wakeup=0;udc.port.configured=v;
            udc.config=usb_device_config(&udc,v);
            if(udc.config)for(unsigned k=0;k<udc.config[4];k++)dwc_open(k,0);
        }else dwc_open(x,v);
        usb_write(DWC_ENABLE,dwc.mask);
        if(action==USB_APPLY_CONFIG)usb_notify(&udc,USB_DEV_CONFIG,v,0);
        else usb_notify(&udc,USB_DEV_INTERFACE,x,v);
    }
    dwc_reply(0);
}
static void dwc_request(void){
    int n=usb_request(&udc,packet+128);
    if(n<0){dwc_stall();return;}
    if(udc.action){dwc_apply();return;}
    if(!udc.setup.type&&udc.setup.request==5)
        usb_write(DWC_CFG,(usb_read(DWC_CFG)&~(127u<<4))|(udc.port.address<<4));
    dwc_reply(n);
}
static void dwc_out(unsigned flags){
    dwc_dma_complete(packet,64);
    if(flags&8){
        dwc.pending=dwc.sent=dwc.length=dwc.zlp=dwc.received=0;
        udc.test=0;
        udc.setup=(UsbSetup){packet[0],packet[1],usb_word(packet+2),usb_word(packet+4),usb_word(packet+6)};
        if(!(udc.setup.type&128)&&udc.setup.length){
            if((!(udc.setup.type&0x60)&&udc.setup.request!=7)||!udc.profile.control||
               udc.setup.length>udc.port.caps.max_control)
                dwc_stall();
            else dwc_receive(64);
            return;
        }
        dwc_request();
    }else if(flags&1){
        if((udc.setup.type&128)||!udc.setup.length){dwc_receive(8);return;}
        unsigned n=64-(usb_read(DWC_OUT+16)&127);
        if(n>udc.setup.length-dwc.received){dwc_stall();return;}
        memcpy(packet+128+dwc.received,packet,n);
        dwc.received+=n;
        if(dwc.received==udc.setup.length)dwc_request();
        else if(n<64)dwc_stall();
        else dwc_receive(64);
    }
}
static void dwc_bus_reset(void){
    udc.port.address=udc.port.configured=udc.port.suspended=udc.port.wakeup=0;
    udc.config=0;udc.test=0;udc.port.high=0;
    dwc.mask=0x10001;dwc.stopping=dwc.errors=dwc.disabling=dwc.iso=0;
    dwc.check=dwc.timeout=dwc.pulse=usb.due=0;
    dwc.flush=dwc.flushing=dwc.pending=dwc.sent=dwc.length=dwc.zlp=0;
    usb_write(DWC_CFG,(1u<<18)|(udc.port.caps.high_speed?0:3));
    usb_write(DWC_ENABLE,dwc.mask);
    for(unsigned i=1;i<32;i++)if(udc.ep[i].size){
        usb_write(dwc_reg(i),0);usb_write(dwc_reg(i)+8,~0u);
        dwc_clear_ep(i);
        usb_queue_retire(&udc.returns,&udc.queue[i],USB_DEV_CANCELLED,0);
    }
    usb_write(DWC_IN+8,~0u);usb_write(DWC_OUT+8,~0u);
    usb_write(0x810,15);usb_write(0x814,15);
    usb_write(DWC_IN,DWC_ACTIVE);
    dwc_receive(8);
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
        udc.port.connected=1;
        usb_write(DWC_STATUS,~0u);dwc_bus_reset();
        gic_enable(hw.usb_irq);
        usb_write(DWC_MASK,DWC_EVENTS);
        usb_write(DWC_AHB,(1u<<5)|1);
        usb_write(DWC_CTL,(1u<<10)|(1u<<8));
    }
    return 1;
}
static int dwc_wake(void){
    uint64_t now=pi_ticks();
    if(!udc.port.connected||!udc.port.suspended||!udc.port.wakeup||dwc.pulse||now-dwc.sleep<hz/200)return 0;
    usb_write(DWC_CTL,usb_read(DWC_CTL)|1);
    dwc.pulse=now+hz/500;dwc_alarm();return 1;
}
static void dwc_device_start(void){
    unsigned caps=usb_read(0x48);
    if((caps&7)>4||((caps>>3)&3)!=2)return;
    usb_write(DWC_MASK,0);usb_write(DWC_AHB,0);
    if(!(usb_read(DWC_STATUS)&1))usb_write(DWC_CTL,DWC_DISCONNECT);
    usb_write(DWC_USB,(usb_read(DWC_USB)&~(1u<<29))|(1u<<30));
    usb_schedule(DWC_ROLE,100000);
}
static void dwc_ready(void){
    static uint8_t id[]={18,1,0,2,0,0,0,64,0,0,0,0,0,1,0,0,0,1};
    static const uint8_t cfg[]={9,2,18,0,1,1,0,0xc0,0,9,4,0,0,0,0xff,0,0,0};
    static const UsbDescriptor tree={cfg,sizeof cfg};
    usb_write(DWC_CTL,DWC_DISCONNECT);
    usb_write(DWC_AHB,1u<<5);
    usb.phase=DWC_READY;
    pi_device[pi_controller].driver="DWC2 device";
    pi_log("DWC2 device ready\n");
    udc.port=(UsbDevicePort){.caps=dwc_caps(),.configure=dwc_configure,.connect=dwc_connect,
        .endpoint=dwc_endpoint,.submit=dwc_submit,.enqueue=dwc_enqueue,.frame=dwc_frame,.cancel=dwc_cancel,.halt=dwc_halt,.wake=dwc_wake};
    native_usb_device=&udc.port;
    if(!hw.usb_vid)return;
    id[8]=hw.usb_vid;id[9]=hw.usb_vid>>8;id[10]=hw.usb_pid;id[11]=hw.usb_pid>>8;
    if(dwc_configure(&(UsbDeviceProfile){.device=id,.full=&tree,.high=&tree,.count=1}))dwc_connect(1);
}
static void dwc_endpoints(unsigned status){
    unsigned bits=usb_read(DWC_DAINT)&dwc.mask;
    unsigned missed=dwc.iso&((status&DWC_MISS_IN?65535u:0)|(status&DWC_MISS_OUT?0xffff0000u:0));
    while(bits){
        unsigned i=__builtin_ctz(bits),reg=dwc_reg(i);
        bits&=bits-1;
        unsigned flags=usb_read(reg+8);
        usb_write(reg+8,flags);
        if(flags&15)missed&=~(1u<<i); // completion may immediately rearm the endpoint
        if(i==16)dwc_out(flags);
        else if(!i){
            if(flags&12){udc.test=0;dwc_stall();}
            else if((flags&1)&&udc.test){
                usb_write(DWC_CTL,(usb_read(DWC_CTL)&~(7u<<4))|(udc.test<<4));
                udc.test=0;
            }
            else if((flags&1)&&(dwc.sent<dwc.length||dwc.zlp))dwc_send();
        }else dwc_transfer(i,flags);
    }
    for(;missed;missed&=missed-1){
        unsigned i=__builtin_ctz(missed);
        if(dwc_cancel(usb_address(i)))dwc.errors|=1u<<i;
    }
}
static void dwc_device_step(void){
    if(usb.phase!=DWC_READY){
        unsigned phase=usb.phase,reset=usb_read(DWC_RST);
        usb.phase=OFF;usb.due=0;
        if((usb_read(DWC_STATUS)&1)||!(reset&(1u<<31))||(reset&1)){
            pi_log("DWC2 peripheral unavailable\n");return;
        }
        if(phase==DWC_ROLE){usb_write(DWC_RST,1);usb_schedule(DWC_RESET,10000);}
        else if(phase==DWC_RESET)dwc_ready();
        return;
    }
    if(!udc.port.connected)return;
    uint64_t now=pi_ticks();
    unsigned status=usb_read(DWC_STATUS)&(DWC_EVENTS|DWC_NAK);
    usb_write(DWC_STATUS,status&~(DWC_IN_IRQ|DWC_OUT_IRQ|DWC_NAK));
    if(status&DWC_OTG){
        unsigned otg=usb_read(4);
        usb_write(4,otg);
        if(otg&4)status|=DWC_LOST;
    }
    if(status&(DWC_BUS_RESET|DWC_LOST)){
        usb_write(DWC_CTL,(1u<<10)|(1u<<8));
        dwc_bus_reset();
        usb_notify(&udc,status&DWC_LOST?USB_DEV_DETACH:USB_DEV_RESET,0,0);
    }else{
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
        if(status&DWC_NAK){
            unsigned out=dwc.stopping&0xffff0000u;
            for(;out;out&=out-1)dwc_disable(__builtin_ctz(out));
        }
        if(!(dwc.stopping>>16)&&(usb_read(DWC_CTL)&((1u<<9)|8)))
            usb_write(DWC_CTL,(usb_read(DWC_CTL)&~(1u<<9))|(1u<<10));
        if(!(dwc.stopping&65535))usb_write(0x810,15);
        if(dwc.flush||dwc.flushing)dwc_flush(now);
        if(dwc.pending&&!(dwc.pending&dwc.stopping))dwc_apply();
        if(dwc.pulse&&now>=dwc.pulse){
            dwc.pulse=0;usb_write(DWC_CTL,usb_read(DWC_CTL)&~1u);
        }
        if(dwc.timeout&&now>=dwc.timeout){
            usb_write(DWC_MASK,0);usb_write(DWC_CTL,DWC_DISCONNECT);
            usb.due=0;usb.phase=OFF;native_usb_device=0;
            udc.port.connected=0;
            pi_log("DWC2 endpoint stop timeout\n");
            usb_notify(&udc,USB_DEV_ERROR,0,0);return;
        }
    }
    dwc_alarm();
    if(udc.port.connected)usb_write(DWC_MASK,DWC_EVENTS|((dwc.stopping&~dwc.disabling)>>16?DWC_NAK:0));
}
