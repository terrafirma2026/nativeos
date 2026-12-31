// One buffer DMA operation per endpoint direction. The foreground owns all writes.
#include "device_control.h"
enum {
    DWC_ROLE=INPUT+1,DWC_RESET,DWC_READY,
    DWC_AHB=8,DWC_USB=12,DWC_RST=16,DWC_STATUS=20,DWC_MASK=24,
    DWC_CFG=0x800,DWC_CTL=0x804,DWC_SPEED=0x808,DWC_DAINT=0x818,DWC_ENABLE=0x81c,
    DWC_IN=0x900,DWC_OUT=0xb00,
    DWC_ACTIVE=1<<15,DWC_STALL=1<<21,DWC_CNAK=1<<26,DWC_SNAK=1<<27,
    DWC_DATA0=1<<28,DWC_DISABLE=1<<30,DWC_RUN=1u<<31,DWC_DISCONNECT=2,
    DWC_OTG=4,DWC_NAK=1<<7,DWC_SUSPEND=1<<11,DWC_BUS_RESET=1<<12,DWC_ENUM=1<<13,
    DWC_IN_IRQ=1<<18,DWC_OUT_IRQ=1<<19,DWC_MISS_IN=1<<20,DWC_MISS_OUT=1<<21,
    DWC_LOST=1<<29,DWC_WAKE=1u<<31,
    DWC_EVENTS=DWC_OTG|DWC_BUS_RESET|DWC_ENUM|DWC_IN_IRQ|DWC_OUT_IRQ|DWC_SUSPEND|
               DWC_WAKE|DWC_LOST|DWC_MISS_IN|DWC_MISS_OUT
};
static UsbFunction udc;
UsbDevicePort *volatile native_usb_device;
static struct {
    unsigned mask,stopping,disabling,errors,flush,flushing,iso;
    uint64_t timeout,pulse,check,sleep;
    unsigned sent,length,received,zlp,pending;
    uint8_t fifo[16];
    uint16_t direct[32]; // only unqueued transfers need a stored length
} dwc;
static unsigned dwc_reg(unsigned i){return DWC_IN+32*i;}
static void dwc_alarm(void){
    uint64_t next=dwc.timeout;
    if(dwc.pulse&&(!next||dwc.pulse<next))next=dwc.pulse;
    if(dwc.check&&(!next||dwc.check<next))next=dwc.check;
    usb.due=next;
}
static UsbDeviceCaps dwc_caps(void){
    unsigned dirs=usb_read(0x44),cfg=usb_read(0x48),extra=usb_read(0x50);
    unsigned widths=usb_read(0x4c),size=widths&15,count=(widths>>4)&7;
    UsbDeviceCaps c={.fifo_words=widths>>16,.max_control=sizeof packet-128,
                     .max_bytes=(1u<<(11+(size>8?8:size)))-1,
                     .max_packets=(1u<<(4+(count>6?6:count)))-1,.transactions=3,
                     .high_speed=!!(cfg&(3u<<6)),.remote_wake=1};
    // Shared Tx FIFOs need different cancellation semantics. Expose only independent FIFOs.
    if(extra&(1u<<25))c.tx_fifos=(extra>>26)&15;
    for(unsigned i=1;i<=((cfg>>10)&15);i++){
        unsigned dir=dirs>>(i*2);
        if(!(dir&2)&&c.tx_fifos)c.in|=1u<<i;
        if(!(dir&1))c.out|=1u<<i;
    }
    return c;
}
static int dwc_fifos(const uint16_t *need){
    // Validate fixed FIFOs or plan dynamic ones before changing hardware.
    unsigned dynamic=usb_read(0x48)&(1u<<19),tx=0,rx=64,words=0;
    uint16_t depth[16];
    for(unsigned i=1;i<32;i++)if(need[i]){
        unsigned n=(need[i]+3)/4;
        if(i>=16){
            if(rx<n+64)rx=n+64;
            continue;
        }
        if(n<16)n=16;
        depth[++tx]=n;
        if(!dynamic&&n>usb_read(0x100+4*tx)>>16)return 0;
        words+=n;
    }
    if(!tx&&rx==64)return 1;
    if(!dynamic)return rx<=usb_read(0x24);
    unsigned base=rx+32;
    if(base+words>udc.port.caps.fifo_words)return 0;
    usb_write(0x24,rx);usb_write(0x28,(32u<<16)|rx);
    for(unsigned k=1;k<=tx;k++){
        usb_write(0x100+4*k,((unsigned)depth[k]<<16)|base);
        base+=depth[k];
    }
    usb_write(0x5c,(base<<16)|udc.port.caps.fifo_words);
    return 1;
}
static int dwc_configure(const UsbDeviceProfile *profile){
    uint16_t need[32]={0};
    if(usb.phase!=DWC_READY||udc.port.connected||udc.returns.first||!usb_plan(&udc.port.caps,profile,need)||
       !dwc_dma_range(profile->arena,profile->bytes)||!dwc_fifos(need))return 0;
    udc.profile=*profile;
    unsigned offset=0,fifo=0;
    for(unsigned i=1;i<32;i++){
        udc.ep[i]=(UsbDeviceEndpoint){0};
        if(!need[i])continue;
        udc.ep[i].data=profile->arena+offset;
        offset+=usb_device_stride(need[i]);
        if(i<16)dwc.fifo[i]=++fifo;
    }
    return 1;
}
static const UsbDeviceEndpoint *dwc_endpoint(unsigned a){
    if(!usb_valid_ep(a))return 0;
    UsbDeviceEndpoint *ep=&udc.ep[usb_slot(a)];
    return ep->size?ep:0;
}
static unsigned dwc_frame(void){
    return (usb_read(DWC_SPEED)>>(udc.port.high?11:8))&2047;
}
static void dwc_arm(unsigned i){
    UsbDeviceEndpoint *ep=&udc.ep[i];
    UsbTransfer *r=udc.queue[i].head;
    unsigned bytes=r?r->bytes:dwc.direct[i];
    unsigned packets=bytes>ep->size?(bytes+ep->size-1)/ep->size:1;
    unsigned reg=dwc_reg(i),ctl=usb_read(reg),size=(packets<<19)|bytes;
    if(i<16&&ep->type!=USB_PIPE_BULK)size|=packets<<29;
    if(ep->type==USB_PIPE_ISO){
        ctl&=~(3u<<28);
        ctl|=(usb_read(DWC_SPEED)&256)?1u<<28:1u<<29;
    }
    usb_write(reg+8,~0u);
    usb_write(reg+16,size);
    usb_write(reg+20,dwc_dma(r?r->data:ep->data,bytes,i>=16));
    usb_write(reg,(ctl&~(DWC_DISABLE|DWC_SNAK))|DWC_RUN|DWC_CNAK);
}
static int dwc_offer(unsigned a,UsbDeviceTransfer *r,unsigned bytes){
    unsigned i=usb_slot(a),bit=1u<<i;
    UsbDeviceEndpoint *ep=&udc.ep[i];
    if(!usb_valid_ep(a)||!udc.port.connected||!udc.port.configured||udc.port.suspended||
       ((dwc.pending|dwc.stopping)&bit))return 0;
    if(!usb_device_accept(&udc,i,r,bytes))return 0;
    if(!r)dwc.direct[i]=bytes;
    if(!ep->busy){ep->busy=1;dwc_arm(i);}
    return 1;
}
static int dwc_submit(unsigned a,unsigned bytes){return dwc_offer(a,0,bytes);}
static int dwc_enqueue(unsigned a,UsbDeviceTransfer *r){
    return r&&!((uintptr_t)r->data&63)&&dwc_dma_range(r->data,r->bytes)&&dwc_offer(a,r,r->bytes);
}
static int dwc_halt(unsigned a,int on){
    const UsbDeviceEndpoint *ep=dwc_endpoint(a);
    if(!udc.port.connected||!ep||ep->busy||ep->type==USB_PIPE_ISO)return 0;
    unsigned i=usb_slot(a),reg=dwc_reg(i);
    udc.ep[i].halted=!!on;
    usb_write(reg,(usb_read(reg)&~DWC_STALL)|(on?DWC_STALL:DWC_DATA0));
    usb_notify(&udc,USB_DEV_HALT,a,!!on);return 1;
}
static void dwc_finish(unsigned i,enum UsbDeviceEvent event,unsigned bytes){
    unsigned bit=1u<<i;
    dwc.stopping&=~bit;dwc.disabling&=~bit;dwc.errors&=~bit;
    if(!dwc.stopping)dwc.timeout=0;
    UsbQueue *q=&udc.queue[i];
    if(!q->head){
        udc.ep[i].busy=0;
        usb_notify(&udc,event,usb_address(i),bytes);
        return;
    }
    usb_queue_retire(&udc.returns,q,event,bytes);
    if(q->head)dwc_arm(i);
    else udc.ep[i].busy=0;
}
static int dwc_cancel(unsigned a){
    const UsbDeviceEndpoint *ep=dwc_endpoint(a);
    unsigned i=usb_slot(a),bit=1u<<i;
    if(!udc.port.connected||!udc.port.configured||!ep||!ep->busy||(dwc.stopping&bit))return 0;
    if(!dwc.stopping)dwc.timeout=pi_ticks()+hz/100;
    dwc.stopping|=bit;
    if(i<16){
        usb_write(0x810,usb_read(0x810)|64);
        usb_write(dwc_reg(i),usb_read(dwc_reg(i))|DWC_SNAK);
    }else{
        usb_write(DWC_CTL,usb_read(DWC_CTL)|(1u<<9));
        if(usb_read(DWC_MASK))usb_write(DWC_MASK,usb_read(DWC_MASK)|DWC_NAK);
    }
    dwc_alarm();return 1;
}
static void dwc_disable(unsigned i){
    unsigned bit=1u<<i,reg=dwc_reg(i);
    if(dwc.disabling&bit)return;
    dwc.disabling|=bit;
    if(usb_read(reg)&DWC_RUN)usb_write(reg,usb_read(reg)|DWC_DISABLE|DWC_SNAK);
    else if(i<16)dwc.flush|=bit;
    else dwc_finish(i,dwc.errors&bit?USB_DEV_ERROR:USB_DEV_CANCELLED,0);
}
static void dwc_flush(uint64_t now){
    if(dwc.flushing){
        if(now<dwc.check)return;
        unsigned bit=dwc.flushing;
        dwc.flushing=0;dwc.check=0;
        if(usb_read(DWC_RST)&32){dwc.timeout=now;return;}
        dwc_finish(__builtin_ctz(bit),dwc.errors&bit?USB_DEV_ERROR:USB_DEV_CANCELLED,0);
    }
    if(dwc.flush){
        unsigned i=__builtin_ctz(dwc.flush);
        dwc.flushing=1u<<i;dwc.flush&=~dwc.flushing;
        usb_write(DWC_RST,32|(dwc.fifo[i]<<6));
        dwc.check=now+hz/10000;
    }
}
static void dwc_transfer(unsigned i,unsigned flags){
    unsigned bit=1u<<i;
    UsbDeviceEndpoint *ep=&udc.ep[i];
    if(!ep->busy)return;
    if(dwc.stopping&bit){
        if((dwc.flush|dwc.flushing)&bit)return;
        if(flags&3){
            if(i<16)dwc.flush|=bit;
            else dwc_finish(i,dwc.errors&bit?USB_DEV_ERROR:USB_DEV_CANCELLED,0);
        }else if(i<16&&(flags&64))dwc_disable(i);
        return;
    }
    if(!(flags&15))return;
    unsigned left=usb_read(dwc_reg(i)+16)&0x7ffff;
    UsbTransfer *r=udc.queue[i].head;
    unsigned bytes=r?r->bytes:dwc.direct[i];
    if((flags&14)||left>bytes){
        dwc_finish(i,USB_DEV_ERROR,0);return;
    }
    unsigned n=bytes-left;
    if(i>=16)dwc_dma_complete(r?r->data:ep->data,n);
    dwc_finish(i,USB_DEV_COMPLETE,n);
}
