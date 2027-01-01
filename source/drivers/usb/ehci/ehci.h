// EHCI 1.0 asynchronous schedule. Each RK3588 controller owns one physical
// port. The permanent reclamation head never leaves the ring. The working
// queue is reused only after the controller acknowledges async advance.
enum { EH_DONE=1,EH_ERR=2,EH_PORT=4,EH_FATAL=16,EH_ADVANCE=32,
       EH_IRQ=EH_DONE|EH_ERR|EH_PORT|EH_FATAL|EH_ADVANCE,
       EH_ACTIVE=128,EH_IOC=1<<15,EH_DATA1=1u<<31,
       EH_OWNER=1<<13,EH_POWER=1<<12,EH_CHANGE=0x2a };
typedef struct {uint32_t next,alt,token,page[5],high[5],pad[3];} EhTd;
typedef struct {
    uint32_t link,endpoint,caps,current,next,alt,token,page[5],high[5],pad[7];
} EhQh;
typedef struct {EhQh head,work;EhTd td[3];UsbSetup setup;} EhDma;
_Static_assert(sizeof(EhQh)==96&&sizeof(EhTd)==64&&sizeof(EhDma)<=3840,"EHCI schedule");
typedef struct EhHost {
    IoTask task;
    IoWork *wake;
    EngineChannel channel;
    volatile uint32_t *op;
    EhDma *dma;
    XSlot disk;
    unsigned slot,irq,ports,power,active,online,change,address,aborted;
    unsigned ep[2],toggle[2],phase,events;
    int result;
} EhHost;
static EhHost eh_hosts[USB2_BUSES];
static volatile unsigned eh_pending;
// An empty root port is a controller resource, not a peripheral.
static const XSlot *eh_device(unsigned i){
    const XSlot *s=&eh_hosts[i].disk;
    return s->port&&!s->retiring?s:NULL;
}
static IoTask *eh_task(EhHost *h){return &h->task;}
static void eh_wake(EhHost *h){
    __atomic_fetch_or(&eh_pending,1u<<(h-eh_hosts),__ATOMIC_RELEASE);
}
static int eh_busy(void){
    for(unsigned i=0;i<ehci_count;i++)if(eh_hosts[i].task.run)return 1;
    return 0;
}
int ehci_irq(unsigned id){
    for(unsigned i=0;i<ehci_count;i++){
        EhHost *h=eh_hosts+i;
        if(h->active&&h->irq==id){
            unsigned flags=h->op[1]&EH_IRQ;
            if(!flags)return 0;
            h->op[1]=flags;
            __atomic_fetch_or(&h->events,flags,__ATOMIC_RELEASE);
            eh_wake(h);
            return 1;
        }
    }
    return 0;
}
static uint32_t eh_addr(const void *p){return (uintptr_t)p;}
static void eh_retire(EhHost *h){
    h->aborted=1;
    h->change=1;
    if(h->disk.port){
        h->disk.retiring=1;
        h->disk.ready=0;
        usb_changed();
    }
}
static void eh_halt(EhHost *h){
    if(!h->active)return;
    h->op[2]=0;
    h->op[0]=0;
    usb2_route(h->irq,0);
    h->active=0;
    eh_retire(h);
    h->result=IO_FAILED;
    io_signal(&h->wake);
    // Keep DMA pinned. A missing IRQ never proves that the bus stopped.
    eh_wake(h);
}
static void eh_stop(void){
    for(unsigned i=0;i<ehci_count;i++)eh_halt(eh_hosts+i);
}
static int eh_wait(void *ctx,Engine *e){
    EhHost *h=ctx;
    if(h->result)return h->result;
    if(channel_expired(&h->channel,e->now))return IO_TIMEOUT;
    channel_due(&h->channel,e);
    io_listen(&h->wake);
    return IO_PENDING;
}
static EhTd eh_td(unsigned pid,unsigned flags,void *p,unsigned len,EhTd *next){
    EhTd td={.next=next?eh_addr(next):1,.alt=1,
        .token=(len<<16)|flags|(3<<10)|(pid<<8)|EH_ACTIVE};
    td.page[0]=eh_addr(p);
    return td;
}
static int eh_submit(EhHost *h,unsigned ep,unsigned packet){
    if(!h->active||h->aborted)return 0;
    EhDma *d=h->dma;
    unsigned ticket=channel_begin(&h->channel,channel_deadline(ticks(),10*hz));
    if(!ticket)return 0;
    d->work=(EhQh){.link=eh_addr(&d->head)|2,.endpoint=h->address|(ep<<8)|(2<<12)|
        (1<<14)|(packet<<16)|(4<<28),.caps=1u<<30,.next=eh_addr(d->td),.alt=1};
    h->result=0;
    h->phase=1;
    dma_publish32(&d->head.link,eh_addr(&d->work)|2);
    int rc=io_await(eh_wait,h,&h->channel);
    if(rc==IO_TIMEOUT||!h->result)eh_halt(h);
    if(!channel_retire(&h->channel,ticket)||rc!=IO_DONE||h->aborted)return 0;
    dma_acquire();
    return 1;
}
static int eh_control(EhHost *h,UsbSetup q){
    EhDma *d=h->dma;
    EhTd *t=d->td;
    d->setup=q;
    unsigned in=q.type>>7;
    t[0]=eh_td(2,0,&d->setup,8,t+(q.length?1:2));
    if(q.length){
        t[1]=eh_td(in,EH_DATA1,h->disk.data,q.length,t+2);
        t[1].alt=eh_addr(t+2);
    }
    t[2]=eh_td(!in,EH_DATA1|EH_IOC,NULL,0,NULL);
    return eh_submit(h,0,64)&&!(t[0].token&0xfc)&&!(t[2].token&0xfc)&&
           (!q.length||!(t[1].token&0x7fff00fc));
}
static int eh_bulk(XSlot *s,int in,UINT8 *data,unsigned bytes){
    EhHost *h=s->eh;
    if(s->retiring||bytes>4096-((uintptr_t)data&4095))return -1;
    EhTd *td=h->dma->td;
    *td=eh_td(in,h->toggle[in]|EH_IOC,data,bytes,NULL);
    if(!eh_submit(h,h->ep[in],512))return -1;
    unsigned token=td->token,left=(token>>16)&32767;
    if((token&0xfc)||left>bytes){
        s->diag=token&255;
        if((token&0xfc)==64&&eh_control(h,(UsbSetup){2,1,0,h->ep[in]|(in<<7),0})){
            h->toggle[in]=0;s->stalls++;return -2;
        }
        return -1;
    }
    h->toggle[in]=token&EH_DATA1;
    return bytes-left;
}
static int eh_disk(EhHost *h){
    XSlot *s=&h->disk;
    uint8_t *a=s->data;
    h->address=h->toggle[0]=h->toggle[1]=0;
    if(!eh_control(h,(UsbSetup){128,6,256,0,8})||a[0]!=18||a[1]!=1||a[7]!=64||
       !eh_control(h,(UsbSetup){0,5,1,0,0}))return 0;
    io_delay(ticks_ms(2));
    h->address=1;
    if(!eh_control(h,(UsbSetup){128,6,256,0,18})||a[0]!=18||a[1]!=1||a[7]!=64||!a[17])return 0;
    s->vid=usb_word(a+8);s->pid=usb_word(a+10);
    if(!eh_control(h,(UsbSetup){128,6,512,0,9})||a[0]!=9||a[1]!=2)return 0;
    unsigned n=usb_word(a+2),cfg=a[5];
    UsbConfig c;
    if(n<18||n>4096||!cfg||!eh_control(h,(UsbSetup){128,6,512,0,n})||
       !usb_parse_config(&c,a,n,3,0)||a[5]!=cfg||c.function.cls!=USB_STORAGE||
       !eh_control(h,(UsbSetup){0,9,cfg,0,0}))return 0;
    h->ep[0]=c.function.out>>1;h->ep[1]=c.function.in>>1;
    s->cls=USB_STORAGE;
    s->storage_probe=1;
    io_delay(ticks_ms(50));
    while(!h->aborted){
        s->probe_due=0;
        if(xcapacity(s))return 1;
        if(!s->probe_due)break;
        io_await(delay_step,&s->probe_due,NULL);
    }
    return 0;
}
// Retire the old mount before assigning address 1 again. Each RK3588
// EHCI instance has one connector and an independent address space.
static void eh_work(void){
    EhHost *h=executing->work.owner;
    volatile uint32_t *op=h->op;
    EhDma *d=h->dma;
    if(!h->online&&h->active){
        op[2]=0;op[0]=2;
        io_delay(ticks_ms(2));
        if(!h->active||(op[0]&2)){eh_halt(h);return;}
        d->head=(EhQh){.link=eh_addr(&d->head)|2,.endpoint=(1<<15)|(2<<12)|(64<<16),
            .caps=1u<<30,.next=1,.alt=1,.token=64};
        op[4]=0;op[6]=eh_addr(&d->head);
        op[1]=63;
        dma_publish32(op,0x10021); // one microframe, async schedule, run
        op[16]=1;
        if(h->power)op[17]=EH_POWER;
        io_delay(ticks_ms(20));
        if(!h->active||(op[1]&0xb010)!=0x8000){eh_halt(h);return;}
        h->online=1;
        arm_device[h->slot].driver="EHCI";
        usb_log("EHCI online\n");
        // Reset can set CSC before the global port interrupt was cleared.
        for(unsigned i=0;i<h->ports;i++){
            unsigned st=op[17+i];
            if(st&EH_CHANGE)op[17+i]=st;
        }
        op[2]=EH_IRQ;
        h->change=1;
    }
    while(h->change){
        XSlot *s=&h->disk;
        if(s->users)return;
        h->change=0;
        if(s->port){
            usb_unmount(s);
            usb_log("EHCI detached\n");
            *s=(XSlot){0};
            usb_changed();
        }
        if(!h->active||usb_closing)return;
        h->aborted=0;
        volatile uint32_t *port=op+17;
        unsigned st=*port;
        if((st&(EH_OWNER|9))!=1)continue;
        io_delay(ticks_ms(100));
        st=*port;
        if(h->aborted||(st&(EH_OWNER|11))!=1)continue;
        if((st&0xc00)!=0x400){
            *port=h->power|256;
            io_delay(ticks_ms(55));
            if(h->aborted)continue;
            *port=h->power;
            io_delay(ticks_ms(10));
            st=*port;
            if(h->aborted||(st&(EH_OWNER|0x10b))!=1)continue;
        }
        if(!(st&4)){
            *port=h->power|EH_OWNER;
            continue;
        }
        *s=(XSlot){.eh=h,.input=(void *)d,.data=(uint8_t *)d+4096,.speed=3,.port=1};
        int ok=eh_disk(h);
        if(h->aborted)continue;
        s->storage_probe=0;
        s->ready=ok;
        usb_changed();
        if(ok){usb_log("EHCI disk ready\n");xmount(s);}
    }
}
static void eh_service(void){
    unsigned pending=__atomic_exchange_n(&eh_pending,0,__ATOMIC_ACQUIRE);
    while(pending){
        EhHost *h=eh_hosts+__builtin_ctz(pending);
        pending&=pending-1;
        volatile uint32_t *op=h->op;
        unsigned flags=__atomic_exchange_n(&h->events,0,__ATOMIC_ACQUIRE);
        if(flags&EH_FATAL)eh_halt(h);
        if(flags&EH_PORT){
            for(unsigned i=0;i<h->ports;i++){
                unsigned state=op[17+i];
                if(!(state&EH_CHANGE))continue;
                op[17+i]=state;
                if(!i&&((state&10)||!(state&1)||(h->disk.port&&!(state&4))))eh_retire(h);
            }
        }
        if(h->active&&h->phase==1&&((flags&(EH_DONE|EH_ERR))||h->aborted)){
            // EHCI 4.8.2. Remove the working QH, publish the new link,
            // then request an interrupt when cached references are gone.
            h->phase=2;
            h->dma->head.link=eh_addr(&h->dma->head)|2;
            dma_publish32(op,op[0]|64);
        }else if(h->phase==2&&(flags&EH_ADVANCE)){
            h->phase=0;
            h->result=h->aborted?IO_FAILED:IO_DONE;
            io_signal(&h->wake);
        }
        if(h->change&&!h->task.run&&!h->disk.users&&!task_start(&h->task,h,eh_work))eh_halt(h);
    }
}
static void eh_start(void){
    for(unsigned i=0;i<ehci_count;i++){
        Usb2Bus bus=ehci_bus[i];
        EhHost *h=eh_hosts+i;
        volatile uint32_t *cap=(volatile uint32_t *)bus.base;
        unsigned len=cap[0]&255;
        if(h->dma||len<16||len>128||(len&3)||!(cap[1]&15))continue;
        h->op=cap+len/4;h->slot=bus.slot;h->irq=bus.irq;
        h->ports=cap[1]&15;h->power=(cap[1]&16)?EH_POWER:0;
        if((h->op[0]&0x33)||(h->op[1]&0xf000)!=0x1000)continue;
        h->dma=dma_pages(h->slot,2);
        if(!h->dma)continue;
        zero((void *)h->dma,8192);
        h->op[2]=0;
        if(!usb2_route(h->irq,1)){pages_put((uintptr_t)h->dma);h->dma=NULL;continue;}
        h->active=1;
        if(!task_start(&h->task,h,eh_work))eh_halt(h);
    }
}
