// Controller registers, DMA rings and command completion. The event
// consumer forwards port and transfer events even with a parked caller.
static void xchange(XHost *,unsigned);
static XCompletion *xtransfer_event(XHost *,UINT64,unsigned,unsigned,unsigned,unsigned);
static void xwr(volatile UINT8 *p,unsigned off,UINT32 val){*(volatile UINT32 *)(p+off)=val;}
static void xaddr(volatile UINT8 *p,unsigned off,UINT64 val){
    xwr(p,off,val);xwr(p,off+4,val>>32);
}
static int xwait(volatile UINT8 *p,unsigned off,UINT32 mask,UINT32 want){
    return io_register(p+off,4,mask,want,hz,ticks_us(100));
}
static void *xpage(XHost *hc,unsigned n){
    UINT8 *p=hc?dma_pages(hc->dev->key,n):(void *)(UINTN)pages_get(n,0);
    if(p)zero(p,n*4096);
    return p;
}
static void *xtable(XHost *hc,LinePage *tables,unsigned bytes){
    void *p=line_take(tables,bytes);
    return p?p:xpage(hc,(bytes+4095)/4096);
}
// Reuse is allowed only after the previous endpoint has been dropped.
static int xring(XHost *hc,XRing *r){
    if(channel_busy(&r->channel)||r->queue.head||r->queue.first)return 0;
    if(r->p)zero((UINT8*)r->p,4096);
    else r->p=xpage(hc,1);
    r->tail=0;r->cycle=1;
    return r->p!=NULL;
}
// One admission per command or transfer. Setup, data and status share one
// EP0 ticket. Only the owner publishes TRBs and consumes their events.
static void xcancel(XRing *r){
    channel_cancel(&r->channel,channel_ticket(&r->channel));
}
// Only core 0 consumes the event ring. A parked caller lends its stack
// record until resume, so a different device can drain through its event.
struct XCompletion {
    XHost *hc;
    UINT64 target,irq;
    XRing *ring;
    unsigned ticket,command_slot,*residual;
    XSlot *device;
    int result;
    IoWork *wake;
};
static void xring_stop(XRing *r,int stopped){
    if(r->wait)io_signal(&r->wait->wake);
    if(!stopped){xcancel(r);return;}
    channel_quiesce(&r->channel);
    r->retries=0;
    r->active=0;
    if(r->queue.head){
        usb_queue_retire(&host_returns,&r->queue,r->fault?USB_DEV_ERROR:USB_DEV_CANCELLED,0);
        r->fault=0;
    }
}
static void xslot_stop(XSlot *s,int stopped){
    xring_stop(&s->ep0,stopped);xring_stop(&s->rx,stopped);xring_stop(&s->tx,stopped);
    for(unsigned m=s->extra_mask;m;m&=m-1)xring_stop(s->extra+__builtin_ctz(m),stopped);
}
static UINT64 xpush(XRing *r,UINT64 ptr,unsigned len,unsigned flags){
    volatile UINT32 *p=r->p[r->tail++];
    p[0]=ptr;p[1]=ptr>>32;p[2]=len;dma_publish32(p+3,flags|r->cycle);
    if(r->tail==X_RING_DATA){
        volatile UINT32 *link=r->p[X_RING_DATA];link[0]=(UINTN)r->p;link[1]=0;link[2]=0;
        dma_publish32(link+3,(6<<10)|2|r->cycle);r->cycle^=1;r->tail=0;
    }
    return (UINTN)p;
}
static void xkick(XSlot *s,unsigned ep){
    dma_publish32((volatile UINT32 *)s->host->db+s->slot,ep);
}
static volatile UINT8 *xport(XHost *hc,unsigned port){
    return hc->op+0x400+(port-1)*16;
}
static inline UINT64 xnotification(const XHost *hc){
    return xhost_count==1?usb_irqs:usb_notices[hc->source];
}
static XCompletion xcompletion(XHost *hc,XRing *r,UINT64 target,unsigned *out){
    return (XCompletion){.hc=hc,.target=target,.irq=xnotification(hc),.ring=r,.ticket=channel_ticket(&r->channel),
                         .residual=out};
}
// An EP0 halt can report the setup or data TRB instead of the status
// TRB. Only accept a terminal error on this request, even across the link.
static int xcontrol_fault(XRing *r,UINT64 ptr,unsigned code){
    if(!((code>=2&&code<=6)||code==36))return 0;
    for(unsigned i=2;i<=r->stages;i++){
        unsigned j=r->tail>=i?r->tail-i:r->tail+X_RING_DATA-i;
        if(ptr==(UINTN)r->p[j])return 1;
    }
    return 0;
}
static int xcomplete(XCompletion *c,unsigned id,unsigned status){
    if(!channel_retire(&c->ring->channel,c->ticket))return IO_FAILED;
    unsigned ep=c->ring->ep;
    if(c->residual&&ep!=1)*c->residual=ep?status&0xffffff:id;
    return status>>24?(int)(status>>24):IO_FAILED;
}
static int xpending(XHost *hc){
    return (hc->events[hc->head][3]&1)==hc->cycle;
}
static int xdrain(XHost *hc,XCompletion *current,unsigned budget){
    int rc=IO_PENDING;
    hc->backlog=0;
    // An INTx assertion can race a drain that already consumed the event.
    if(hc->mode==IRQ_INTX&&!xpending(hc)&&(mm32(hc->intr,0)&3)==1){
        xwr(hc->op,4,8);
        xwr(hc->intr,0,3);
    }
    for(unsigned scanned=0;scanned<budget;scanned++){
        volatile UINT32 *p=hc->events[hc->head];
        if((p[3]&1)!=hc->cycle)return IO_PENDING;
        dma_acquire();
        UINT64 ptr=p[0]|((UINT64)p[1]<<32);
        unsigned flags=p[3],kind=flags>>10&63,id=flags>>24,ep=flags>>16&31,status=p[2];
        if(++hc->head==X_EVENTS){hc->head=0;hc->cycle^=1;}
        if(kind==34)xchange(hc,(unsigned)(ptr>>24)&255);
        // Clear EINT and any latched IP before releasing event-handler busy.
        xwr(hc->op,4,8);
        if(mm32(hc->intr,0)&1)xwr(hc->intr,0,3);
        xaddr(hc->intr,24,(UINTN)&hc->events[hc->head]|8);
        if(!(status>>24))continue;
        XCompletion *c;
        if(kind==33){
            // Enable Slot returns a new ID. Other commands name their slot.
            c=hc->command.wait;
            if(!c||ptr!=c->target||(c->command_slot!=256&&id!=c->command_slot))continue;
        }else{
            // Event Data payloads are not TRB addresses.
            if(kind!=32||(flags&4))continue;
            c=xtransfer_event(hc,ptr,id,ep,status>>24,status&0xffffff);
            if(!c)continue;
        }
        if(c==current){
            rc=xcomplete(c,id,status);
            break;
        }else if(!c->result){
            c->result=xcomplete(c,id,status);
            io_signal(&c->wake);
        }
    }
    // Interrupt moderation can coalesce more than one batch. A ready
    // descriptor must force another turn without waiting for a new IRQ.
    if(xpending(hc))hc->backlog=usb_more=1;
    return rc;
}
// A shared vector is a wake hint. Match the actual completion on this ring.
// Normal transfers get a final boundary check. The startup No-Op must
// generate a notification before we accept the controller.
static int xirq_step(void *ctx,Engine *e){
    XCompletion *w=ctx;
    XHost *hc=w->hc;
    if(w->device&&w->device->retiring)return IO_FAILED;
    if(w->result)return w->result;
    UINT64 irq=xnotification(hc),end=w->ring->channel.end;
    int expired=!tick_before(e->now,end);
    if(irq!=w->irq||hc->backlog||(expired&&hc->state!=X_PROBING)){
        w->irq=irq;
        // At expiry include every event already queued, even across batches.
        int rc=xdrain(hc,w,expired?X_EVENTS:X_BATCH);
        if(w->device&&w->device->retiring)return IO_FAILED;
        if(rc)return rc;
    }
    if(expired)return IO_TIMEOUT;
    if(hc->backlog)e->delay=0;
    else{
        engine_due(e,end);
        // During startup only the probing task drains this ring.
        if(hc->state==X_RUNNING)io_listen(&w->wake);
    }
    return IO_PENDING;
}
static unsigned xevent(XCompletion c,XSlot *device){
    XHost *hc=c.hc;
    // The command lock or the slot owner serializes parked requests.
    c.device=device;c.ring->wait=&c;
    hc->waits++;
    int rc=hc->state==X_PROBING?IO_PENDING:xdrain(hc,&c,X_BATCH);
    if(!rc&&io_park&&(!device||!device->retiring)){
        IoRequest request={xirq_step,&c,NULL,INT64_MAX,IO_PENDING};
        rc=io_park(&request);
    }
    c.ring->wait=NULL;
    hc->waits--;
    hc->code=rc>0&&(!device||!device->retiring)?(unsigned)rc:0;
    if(!hc->code)channel_cancel(&c.ring->channel,c.ticket);
    return hc->code;
}
// A timed-out endpoint may still own its data page. Detach the branch
// before anyone can post another transfer to the same DMA storage.
static unsigned xtransfer(XSlot *s,XRing *r,UINT64 target,unsigned *left){
    unsigned code=xevent(xcompletion(s->host,r,target,left),s);
    if(!code)retire_branch(s->host,s->port,s->route);
    return code;
}
// Slot setup and recovery use the command ring. Normal transfers bypass it.
static __attribute__((cold)) int xcommand(XHost *hc,XSlot *device,unsigned flags,UINT64 input,unsigned *id){
    unsigned code=0;
    io_lock(&hc->command_lock);
    // A timed-out command may still reference its input context. Do not
    // reuse the command ring or infer successful Disable Slot on this host.
    if(!hc->command_fault&&(!device||!device->retiring)&&
       channel_begin(&hc->command.channel,channel_deadline(ticks(),ticks_ms(500)))){
        UINT64 p=xpush(&hc->command,input,0,flags);
        XCompletion c=xcompletion(hc,&hc->command,p,id);
        c.command_slot=(flags>>10&63)==9?256:flags>>24;
        dma_publish32((volatile UINT32 *)hc->db,0);
        code=xevent(c,NULL);
        if(!code){
            hc->command_fault=1;
            if(device)retire_branch(hc,device->port,device->route);
        }
    }
    io_unlock(&hc->command_lock);
    return code==1;
}
static int xcmd(XHost *hc,unsigned type,unsigned slot,UINT64 input,unsigned *id){
    return xcommand(hc,NULL,(type<<10)|(slot<<24),input,id);
}
enum { X_RESET_EP=14, X_STOP_EP=15, X_SET_DEQUEUE=16 };
static int xep_command(XSlot *s,unsigned type,unsigned ep,UINT64 input){
    return xcommand(s->host,s,(type<<10)|(ep<<16)|(s->slot<<24),input,NULL)&&!s->retiring;
}
// The producer points past the last submitted TD, including a link wrap.
static inline UINT64 xproducer(XRing *r){return (UINTN)&r->p[r->tail]|r->cycle;}
static int xskip(XSlot *s,XRing *r){
    return xep_command(s,X_SET_DEQUEUE,r->ep,xproducer(r));
}
// xHCI Reset Endpoint with Transfer State Preserve resumes the halted TD.
// Keep its dequeue position, sequence state and original DMA ticket intact.
static int xresume_td(XSlot *s,XRing *r){
    if(r->fault!=4||r->kind==USB_PIPE_ISO||s->tt||r->retries>=3||
       !channel_live(&r->channel)||(mm32(s->output,s->host->stride*r->ep)&7)!=2)return 0;
    unsigned flags=(s->slot<<24)|(r->ep<<16)|(X_RESET_EP<<10)|(1u<<9);
    if(!xcommand(s->host,s,flags,0,NULL)||s->retiring)return 0;
    r->fault=0;r->retries++;s->retries++;
    xkick(s,r->ep);
    return 1;
}
// A Stop Endpoint completion follows any final transfer event on this
// interrupter (xHCI 4.6.9). Halted and Error need different transitions
// to Stopped (4.8). On command failure the owner must retain DMA.
static int xstop_endpoint(XSlot *s,XRing *r){
    if(!r->ep)return 1;
    XHost *hc=s->host;
    unsigned off=hc->stride*r->ep,flags=(s->slot<<24)|(r->ep<<16);
    unsigned state=mm32(s->output,off)&7;
    XSlot *owner=s->retiring?NULL:s;
    if(state==1){
        if(xcommand(hc,owner,flags|(X_STOP_EP<<10),0,NULL))return 1;
        if(hc->code!=19||hc->command_fault)return 0;
        // A transaction error can halt the endpoint while Stop is queued.
        state=mm32(s->output,off)&7;
    }
    if(state==2)return xcommand(hc,owner,flags|(X_RESET_EP<<10),0,NULL);
    if(state==4)return xcommand(hc,owner,flags|(X_SET_DEQUEUE<<10),xproducer(r),NULL);
    return !state||state==3;
}
static int xstart(XHost *hc){
    Device *d=hc->dev;
    volatile UINT8 *p=mapped(d,0,0x500);
    if(!p||p[0]<32||(p[0]&3)||(mm32(p,0)>>24)!=1)return 0;
    hc->cap=p;hc->op=p+p[0];
    UINT32 h=mm32(p,4),h2=mm32(p,8),hcc=mm32(p,16);
    hc->ports=h>>24;hc->slots=h&255;
    hc->stride=hcc&4?64:32;
    hc->dma_bits=hcc&1?64:32; // HCCPARAMS1.AC64, independent of the current buffer pool.
    unsigned db=mm32(p,20)&~3u,rt=mm32(p,24)&~31u,off=(hcc>>16)*4;
    UINT64 n=d->length[0];
    if(!hc->ports||!hc->slots||!db||!rt||db+4ULL*(hc->slots+1)>n||
       rt+64ULL>n||p[0]+0x400+16*hc->ports>n)return 0;
    hc->db=p+db;hc->intr=p+rt+32;
    hc->state=X_HANDOFF;
    for(unsigned k=0;off&&k<128;k++){
        if(off+4ULL>n)return 0;
        UINT32 c=mm32(p,off);
        if((c&255)==1){
            // Request standard OS ownership. Never forcibly clear BIOS-owned.
            p[off+3]=1;
            if(!xwait(p,off,1<<16,0))return 0;
        }
        unsigned next=(c>>8)&255;
        if(!next){off=0;break;}
        off+=4*next;
    }
    if(off)return 0;
    hc->state=X_RESET;
    if(!xwait(hc->op,4,2048,0))return 0;
    xwr(hc->op,0,0);
    if(!xwait(hc->op,4,1,1))return 0;
    xwr(hc->op,0,2);io_delay(ticks_ms(1));
    if(!xwait(hc->op,0,2,0)||!xwait(hc->op,4,2048,0)||!(mm32(hc->op,8)&1))return 0;
    // Keep RUN and the interrupter off until a route is armed. A missing
    // route costs no DMA pages and cannot enter the transfer path.
#ifndef XHCI_PLATFORM_MMIO
    pci_write16(d->key,4,(pci_read(d->key,4)|0x402)&~4u);
    if((pci_read(d->key,4)&0x406)!=0x402)return 0;
#endif
    hc->state=X_NO_IRQ;
    if(!usb_irq_start(hc->source,d,&hc->mode,&hc->pin,(volatile UINT32 *)hc->intr)||!hc->mode)return 0;
    hc->state=X_CONFIGURE;
    // The DCBAA, event ring segment table and scratchpad pointer array
    // have the same lifetime. Rings and scratch buffers stay page-aligned.
    LinePage tables={xpage(hc,1),0};
    hc->dcbaa=line_take(&tables,(hc->slots+1)*sizeof(UINT64));
    hc->events=xpage(hc,1);hc->cycle=1;
    UINT64 *erst=line_take(&tables,16);
    hc->slots_used=xtable(hc,&tables,hc->slots*sizeof(*hc->slots_used));
    hc->root=xtable(hc,&tables,(hc->ports+1)*sizeof(*hc->root));
    if(!hc->dcbaa||!hc->events||!erst||!hc->slots_used||!hc->root||!xring(hc,&hc->command))return 0;
    unsigned scratch=((h2>>27)&31)|((h2>>16)&0x3e0);
    if(scratch){
        if(scratch>512)return 0;
        UINT64 *list=line_take(&tables,scratch*sizeof(UINT64));
        if(!list)list=xpage(hc,1);
        UINT8 *pool=xpage(hc,scratch);
        if(!list||!pool)return 0;
        for(unsigned i=0;i<scratch;i++)list[i]=(UINTN)(pool+4096*i);
        hc->dcbaa[0]=(UINTN)list;
    }
    // Domain attachment fences bus mastering. Enable it only after every
    // ring is mapped, before publishing the ERST for the first DMA read.
#ifndef XHCI_PLATFORM_MMIO
    if(pci_read(d->key,0)!=d->id)return 0;
    pci_write16(d->key,4,pci_read(d->key,4)|4);
    if((pci_read(d->key,4)&6)!=6)return 0;
#endif
    erst[0]=(UINTN)hc->events;erst[1]=X_EVENTS;
    xwr(hc->op,0x38,hc->slots);xaddr(hc->op,0x30,(UINTN)hc->dcbaa);
    xaddr(hc->op,0x18,(UINTN)hc->command.p|1);
    xwr(hc->intr,8,1);xaddr(hc->intr,24,(UINTN)hc->events);
    fence();xaddr(hc->intr,16,(UINTN)erst);
    xwr(hc->intr,4,0); // No interrupt moderation.
    xwr(hc->intr,0,3);
    xwr(hc->op,0,5);
    if(!xwait(hc->op,4,1,0))return 0;
    hc->state=X_PROBING;
    return xcmd(hc,23,0,0,NULL);
}
