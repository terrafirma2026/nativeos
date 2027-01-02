// One buffer DMA operation per endpoint direction. The foreground owns all writes.
#include "device_control.h"
enum {
    DWC_ROLE=INPUT+1,DWC_RESET,DWC_READY,
    DWC_AHB=8,DWC_USB=12,DWC_RST=16,DWC_STATUS=20,DWC_MASK=24,
    DWC_CFG=0x800,DWC_CTL=0x804,DWC_SPEED=0x808,DWC_IN_MASK=0x810,DWC_OUT_MASK=0x814,
    DWC_DAINT=0x818,DWC_ENABLE=0x81c,DWC_IN=0x900,DWC_OUT=0xb00,
    DWC_EP0=0x10001,DWC_IN_BITS=0xffff,DWC_OUT_BITS=0xffff0000u,
    DWC_DONE=1,DWC_DISABLED=2,DWC_SETUP=8,DWC_EP_EVENTS=15,DWC_IN_NAK=64,
    DWC_ACTIVE=1<<15,DWC_STALL=1<<21,DWC_CNAK=1<<26,DWC_SNAK=1<<27,
    DWC_DATA0=1<<28,DWC_DISABLE=1<<30,DWC_RUN=1u<<31,DWC_DISCONNECT=2,
    DWC_OTG=4,DWC_NAK=1<<7,DWC_SUSPEND=1<<11,DWC_BUS_RESET=1<<12,DWC_ENUM=1<<13,
    DWC_IN_IRQ=1<<18,DWC_OUT_IRQ=1<<19,DWC_MISS_IN=1<<20,DWC_MISS_OUT=1<<21,
    DWC_LOST=1<<29,DWC_WAKE=1u<<31,
    DWC_EVENTS=DWC_OTG|DWC_BUS_RESET|DWC_ENUM|DWC_IN_IRQ|DWC_OUT_IRQ|DWC_SUSPEND|
               DWC_WAKE|DWC_LOST|DWC_MISS_IN|DWC_MISS_OUT
};
static UsbFunction udc;
static struct {
    unsigned mask,iso,pending,stopping,disabling,errors,flush;
    uint64_t timeout,pulse,check,sleep;
    uint16_t tx,rx; // EP0 bytes remaining, by direction
    uint8_t zlp,flushing,fifo[16];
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
                     .types=(1<<USB_PIPE_BULK)|(1<<USB_PIPE_INTERRUPT)|(1<<USB_PIPE_ISO),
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
// Size the FIFOs from payloads, then round each DMA slice to whole cache lines.
// Validate the complete plan before programming any dynamic FIFO.
static int dwc_plan(const UsbDeviceProfile *p,uint16_t *stride){
    const UsbDeviceCaps *caps=&udc.port.caps;
    if(!usb_requirements(caps,p,stride)||!dwc_dma_range(p->arena,p->bytes))return 0;
    unsigned dynamic=usb_read(0x48)&(1u<<19),tx=0,rx=64,words=0,bytes=usb_arena_bytes(stride);
    uint16_t depth[16];
    for(unsigned i=1;i<32;i++)if(stride[i]){
        unsigned n=(stride[i]+3)/4;
        if(i>=16){
            if(rx<n+64)rx=n+64;
            continue;
        }
        if(tx>=caps->tx_fifos)return 0;
        if(n<16)n=16;
        depth[++tx]=n;
        if(!dynamic&&n>usb_read(0x100+4*tx)>>16)return 0;
        words+=n;
    }
    if(!bytes)return 1;
    if(!p->arena||((uintptr_t)p->arena&63)||bytes>p->bytes)return 0;
    if(!dynamic)return rx<=usb_read(0x24);
    unsigned base=rx+32;
    if(base+words>caps->fifo_words)return 0;
    usb_write(0x24,rx);usb_write(0x28,(32u<<16)|rx);
    for(unsigned k=1;k<=tx;k++){
        usb_write(0x100+4*k,((unsigned)depth[k]<<16)|base);
        base+=depth[k];
    }
    usb_write(0x5c,(base<<16)|caps->fifo_words);
    return 1;
}
static int dwc_configure(UsbDevicePort *self __attribute__((unused)),const UsbDeviceProfile *profile){
    uint16_t stride[32]={0};
    if(usb.phase!=DWC_READY||udc.port.connected||udc.returns.first||!dwc_plan(profile,stride))return 0;
    usb_bind_profile(&udc,profile,stride);
    unsigned fifo=0;
    for(unsigned i=1;i<16;i++)if(stride[i])dwc.fifo[i]=++fifo;
    return 1;
}
static const UsbDeviceEndpoint *dwc_endpoint(UsbDevicePort *self __attribute__((unused)),unsigned a){
    if(!udc.port.connected||!usb_valid_ep(a))return 0;
    UsbDeviceEndpoint *ep=&udc.ep[usb_slot(a)];
    return ep->size?ep:0;
}
static unsigned dwc_frame(UsbDevicePort *self __attribute__((unused))){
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
static int dwc_submit(UsbDevicePort *self __attribute__((unused)),unsigned a,unsigned bytes){return dwc_offer(a,0,bytes);}
static int dwc_enqueue(UsbDevicePort *self __attribute__((unused)),unsigned a,UsbDeviceTransfer *r){
    return r&&!((uintptr_t)r->data&63)&&dwc_dma_range(r->data,r->bytes)&&dwc_offer(a,r,r->bytes);
}
static int dwc_halt(UsbDevicePort *self __attribute__((unused)),unsigned a,int on){
    const UsbDeviceEndpoint *ep=dwc_endpoint(&udc.port,a);
    if(!udc.port.connected||!ep||ep->busy||ep->type==USB_PIPE_ISO)return 0;
    unsigned i=usb_slot(a);
    udc.ep[i].halted=!!on;
    dwc_update(dwc_reg(i),DWC_STALL,on?DWC_STALL:DWC_DATA0);
    usb_notify(&udc,USB_DEV_HALT,a,!!on);return 1;
}
static void dwc_finish(unsigned i,enum UsbDeviceEvent event,unsigned bytes){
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
// Stop once per active direction. IN waits for a local NAK and FIFO flush.
// OUT shares a single global NAK across all stopping receivers.
static int dwc_stop(unsigned i){
    unsigned bit=1u<<i;
    if(!udc.ep[i].busy||(dwc.stopping&bit))return 0;
    if(!dwc.stopping){dwc.timeout=arm_ticks()+hz/100;dwc_alarm();}
    if(i<16){
        if(!(dwc.stopping&DWC_IN_BITS))usb_write(DWC_IN_MASK,DWC_EP_EVENTS|DWC_IN_NAK);
        dwc_update(dwc_reg(i),0,DWC_SNAK);
    }else{
        if(!(dwc.stopping&DWC_OUT_BITS))dwc_update(DWC_CTL,0,1u<<9);
        unsigned mask=usb_read(DWC_MASK);
        if(mask)usb_write(DWC_MASK,mask|DWC_NAK);
    }
    dwc.stopping|=bit;
    return 1;
}
static int dwc_cancel(UsbDevicePort *self __attribute__((unused)),unsigned a){
    return udc.port.connected&&usb_valid_ep(a)&&dwc_stop(usb_slot(a));
}
static void dwc_stopped(unsigned i){
    unsigned bit=1u<<i;
    enum UsbDeviceEvent event=dwc.errors&bit?USB_DEV_ERROR:USB_DEV_CANCELLED;
    dwc.stopping&=~bit;dwc.disabling&=~bit;dwc.errors&=~bit;
    if(!dwc.stopping)dwc.timeout=0;
    if(i<16){
        if(!(dwc.stopping&DWC_IN_BITS))usb_write(DWC_IN_MASK,DWC_EP_EVENTS);
    }else if(!(dwc.stopping&DWC_OUT_BITS))
        dwc_update(DWC_CTL,1u<<9,1u<<10);
    dwc_finish(i,event,0);
}
static void dwc_disabled(unsigned i){
    if(i<16)dwc.flush|=1u<<i;
    else dwc_stopped(i);
}
static void dwc_disable(unsigned i){
    unsigned bit=1u<<i,reg=dwc_reg(i);
    if(dwc.disabling&bit)return;
    dwc.disabling|=bit;
    unsigned ctl=usb_read(reg);
    if(ctl&DWC_RUN)usb_write(reg,ctl|DWC_DISABLE|DWC_SNAK);
    else dwc_disabled(i);
}
static void dwc_flush(uint64_t now){
    if(dwc.check){
        if(now<dwc.check)return;
        if(usb_read(DWC_RST)&32){dwc.timeout=now;return;}
        dwc.check=0;dwc.flush&=~(1u<<dwc.flushing);
        dwc_stopped(dwc.flushing);
    }
    if(dwc.flush){
        unsigned i=__builtin_ctz(dwc.flush);
        dwc.flushing=i;
        usb_write(DWC_RST,32|(dwc.fifo[i]<<6));
        dwc.check=now+hz/10000;
    }
}
static void dwc_transfer(unsigned i,unsigned flags){
    unsigned bit=1u<<i;
    UsbDeviceEndpoint *ep=&udc.ep[i];
    if(!ep->busy)return;
    if(dwc.stopping&bit){
        if(dwc.flush&bit)return;
        if(flags&(DWC_DONE|DWC_DISABLED))dwc_disabled(i);
        else if(i<16&&(flags&DWC_IN_NAK))dwc_disable(i);
        return;
    }
    if(!(flags&DWC_EP_EVENTS))return;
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
