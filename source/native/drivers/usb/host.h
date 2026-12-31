// Native host pipes. The device handle carries its controller and complete hub
// path. Only the xHCI backend translates USB addresses into context indices.
#pragma once
#include "pipe.h"
#include "host_setup.h"
typedef struct {
    unsigned controller,root,route,speed,translator;
} UsbHostPath;
static inline UsbHostPath usb_host_path(const XSlot *s){
    return (UsbHostPath){s->host->controller,s->port,s->route,s->speed,s->tt};
}
static inline XRing *usb_host_dci(XSlot *s,unsigned ep){
    if(ep<2||ep>31)return NULL;
    if(ep==s->rx.ep)return &s->rx;
    if(ep==s->tx.ep)return &s->tx;
    return (s->extra_mask&(1u<<ep))?s->extra+ep:NULL;
}
static inline XRing *usb_host_endpoint(XSlot *s,unsigned address){
    if(!s||s->retiring||(address&~0x8fu))return NULL;
    if(!(address&15))return &s->ep0;
    return usb_host_dci(s,usb_dci(address));
}
static int usb_host_stop_slot(XSlot *s){
    for(unsigned m=s->extra_mask;m;m&=m-1)
        if(!xstop_endpoint(s,s->extra+__builtin_ctz(m)))return 0;
    return xstop_endpoint(s,&s->rx)&&xstop_endpoint(s,&s->tx)&&xstop_endpoint(s,&s->ep0);
}
static int usb_host_callbacks(XSlot *s){
    if(s->rx.queue.first||s->tx.queue.first||s->ep0.queue.first)return 1;
    for(unsigned m=s->extra_mask;m;m&=m-1)
        if(s->extra[__builtin_ctz(m)].queue.first)return 1;
    return 0;
}
// The DMA owner submits a span in one 64 KiB window. The fast stream path
// batches doorbells and keeps class-specific DMA slices in flight.
static inline int usb_host_span(const void *data,unsigned bytes){
    return data&&bytes<=65536u-((UINTN)data&65535u);
}
static inline UINT64 usb_host_post(XRing *r,UINT8 *data,unsigned bytes,UINT64 end){
    if(!r->p||!usb_host_span(data,bytes)||channel_pending(&r->channel)>=X_RING_CAPACITY)return 0;
    if(end){
        if(!channel_begin(&r->channel,end))return 0;
    }else if(!channel_enqueue(&r->channel))return 0;
    unsigned flags=r->kind==USB_PIPE_ISO?(5u<<10)|(1u<<31):1u<<10;
    if(r->kind==USB_PIPE_ISO&&r->packet&&bytes>r->packet){
        unsigned last=(bytes-1)/r->packet;
        if(r->superspeed){
            flags|=(last/(r->burst+1))<<7;
            last%=r->burst+1;
        }
        flags|=last<<16;
    }
    return xpush(r,(UINTN)data,bytes,flags|32|((r->ep&1)?4:0));
}
static inline int usb_host_actual(unsigned code,unsigned left,unsigned bytes,unsigned in){
    if(left>bytes||(code!=1&&!(in&&code==13))||(!in&&left))return -1;
    return (int)(bytes-left);
}
// Preposted DMA slices share one ring. The reverse map finds a slice in
// constant time. Its forward entry must still own this TRB (zero means free).
enum { X_STREAM_SLICES=4096/64 };
_Static_assert(X_RING_DATA<=255&&X_STREAM_SLICES<=255,"stream indices must fit a byte");
typedef struct {
    UINT8 posted[X_STREAM_SLICES],slice[X_RING_DATA];
} XStream;
static inline int usb_stream_post(XRing *r,XStream *m,unsigned i,UINT8 *data,unsigned bytes){
    if(i>=X_STREAM_SLICES||m->posted[i])return 0;
    unsigned slot=r->tail;
    if(!usb_host_post(r,data,bytes,0))return 0;
    m->posted[i]=slot+1;m->slice[slot]=i;
    return 1;
}
static inline int usb_stream_retire(XRing *r,XStream *m,UINT64 ptr){
    UINT64 offset=ptr-(UINTN)r->p;
    if(offset>=X_RING_DATA*sizeof(XTrb)||offset%sizeof(XTrb))return -1;
    unsigned slot=offset/sizeof(XTrb),i=m->slice[slot];
    if(m->posted[i]!=slot+1||!channel_retire(&r->channel,channel_ticket(&r->channel)))return -1;
    m->posted[i]=0;
    return (int)i;
}
// The caller owns the slot lock. Clear the device halt, then discard the
// consumed transfer at the controller without resetting the producer cycle.
static int usb_host_clear_halt(XSlot *s,XRing *r){
    return !s->retiring&&xctrl(s,0x102,0,usb_address_from_dci(r->ep),0)&&
        xep_command(s,X_RESET_EP,r->ep,0)&&xskip(s,r);
}
// EP0 class requests park the owning I/O task while other endpoints run.
// Data resides in the slot's control page. Serialize with other control users.
static inline int usb_host_control(XSlot *s,UsbSetup setup){
    if(setup.length>4096||!xlock(s))return 0;
    int ok=usb_host_setup(s,setup);
    xunlock(s);return ok;
}
static int usb_host_arm(XSlot *s,XRing *r){
    UsbTransfer *t=r->queue.head;
    r->active=usb_host_post(r,t->data,t->bytes,0);
    if(!r->active)return 0;
    xkick(s,r->ep);
    return 1;
}
// Exclusive class-driver API for a configured data endpoint. Keep the request,
// its context and the controller's DMA allocation alive until done.
static int usb_host_queue(XSlot *s,unsigned address,UsbTransfer *t,int admitted){
    XRing *r=usb_host_endpoint(s,address);
    if(!r||!r->kind||r->fault||!r->p||!t||t->queued||!usb_host_span(t->data,t->bytes)||
       (r->kind==USB_PIPE_ISO&&(r->ep&1)&&t->bytes!=r->payload)||
       (r->kind!=USB_PIPE_BULK&&t->bytes>r->payload)||
       channel_draining(&r->channel)||(!r->active&&channel_busy(&r->channel)))return 0;
    // Slot-owned storage was admitted when the slot was created.
    UINTN off=(UINTN)t->data-(UINTN)s->data;
    if(!admitted&&(off>=4096||t->bytes>4096-off)&&
       (!s->host->dev||!dma_buffer32(s->host->dev->key,t->data,t->bytes?t->bytes:1)))return 0;
    // Publish each periodic TD immediately. Software-only queuing would
    // lose service intervals whenever foreground dispatch was delayed.
    if(r->managed&&r->kind!=USB_PIPE_BULK&&r->active){
        if(!t->done||!usb_host_post(r,t->data,t->bytes,0))return 0;
        usb_queue_push(&r->queue,t);
        xkick(s,r->ep);
        return 1;
    }
    if(!usb_queue_push(&r->queue,t))return 0;
    if(r->active||usb_host_arm(s,r))return 1;
    r->queue.head=r->queue.tail=NULL;t->queued=0;
    return 0;
}
static inline int usb_host_enqueue(XSlot *s,unsigned address,UsbTransfer *t){
    return usb_host_queue(s,address,t,0);
}
static int usb_host_event(XSlot *s,UINT64 ptr,unsigned ep,unsigned result,unsigned left){
    XRing *r=usb_host_dci(s,ep);
    if(!r||!r->active)return 0;
    if(result==14||result==15){
        if(!r->fault&&channel_live(&r->channel))xkick(s,ep);
        return 1;
    }
    if(r->fault||ptr!=r->active||!channel_retire(&r->channel,channel_ticket(&r->channel)))return 1;
    int n=usb_host_actual(result,left,r->queue.head->bytes,ep&1);
    if(n<0&&r->managed){
        // Subsequent TDs can still belong to hardware. The topology task
        // stops the ring and confirms the dequeue position before return.
        r->fault=1;s->diag=result;s->class_due=s->host->due=1;
        return 1;
    }
    r->active=0;
    usb_queue_retire(&host_returns,&r->queue,n<0?USB_DEV_ERROR:USB_DEV_COMPLETE,n<0?0:(unsigned)n);
    if(n<0)s->diag=result;
    else if(r->queue.head){
        if(r->managed&&r->kind!=USB_PIPE_BULK){
            unsigned next=(ptr-(UINTN)r->p)/sizeof(XTrb)+1;
            r->active=(UINTN)r->p[next==X_RING_DATA?0:next];
        }else if(!usb_host_arm(s,r))usb_queue_retire(&host_returns,&r->queue,USB_DEV_ERROR,0);
    }
    usb_more=1;
    return 1;
}
// Called from a parked-capable I/O task. Never return DMA memory to the
// producer on an unconfirmed stop. Slot teardown owns recovery on failure.
static inline int usb_host_cancel(XSlot *s,unsigned address){
    XRing *r=usb_host_endpoint(s,address);
    if(!r||!r->active||channel_draining(&r->channel)||!xpin(s))return 0;
    xcancel(r);
    int ok=xstop_endpoint(s,r)&&!s->retiring&&xskip(s,r);
    if(ok)xring_stop(r,1);
    else retire_branch(s->host,s->port,s->route);
    xunpin(s);
    return ok;
}

// Bind additional data endpoints from a selected interface descriptor.
// The class owner serializes these calls with other changes to the slot context.
static inline unsigned usb_host_keep(XSlot *s){
    return s->rx.ep>s->tx.ep?s->rx.ep:s->tx.ep;
}
static inline void usb_host_release(XSlot *s,XRing *r){
    s->extra_mask&=~(1u<<r->ep);
    pages_put((UINTN)r->p);*r=(XRing){0};
}
static inline int usb_host_open_locked(XSlot *s,const UINT8 *desc,unsigned available,unsigned alt){
    UsbEndpointPlan plan;
    if(!s||!desc||s->retiring||!usb_endpoint_plan(&plan,desc,available,s->speed,alt)||
       !plan.payload||usb_host_endpoint(s,desc[2]))return 0;
    unsigned kind=desc[3]&3,ep=usb_dci(desc[2]);
    if(!s->extra)s->extra=xpage(NULL,1);
    if(!s->extra)return 0;
    XRing *r=s->extra+ep;
    if(!xring(s->host,r))return 0;
    xcontext(s,usb_host_keep(s),0);
    xendpoint_plan(s,r,ep,kind|((ep&1)<<2),plan);
    // Reserve the address immediately, publish the usable pipe only after
    // Configure Endpoint confirms the controller accepted its bandwidth.
    r->kind=USB_PIPE_CONTROL;
    s->extra_mask|=1u<<ep;
    if(xcommit_endpoints(s)){r->kind=kind;return 1;}
    // A lost command response leaves ownership unknown. Retain the page
    // through the normal slot stop and Disable Slot sequence.
    if(!s->host->code||s->host->command_fault||s->retiring){
        retire_branch(s->host,s->port,s->route);
    }else usb_host_release(s,r);
    return 0;
}
static inline int usb_host_close_locked(XSlot *s,unsigned address){
    XRing *r=usb_host_endpoint(s,address);
    if(!r||!(s->extra_mask&(1u<<r->ep))||r->queue.first||r->queue.head||
       channel_busy(&r->channel))return 0;
    // Fence submissions before parking for the stop command.
    r->kind=USB_PIPE_CONTROL;
    if(!xstop_endpoint(s,r)||s->retiring){
        retire_branch(s->host,s->port,s->route);return 0;
    }
    xcontext(s,usb_host_keep(s),r->ep);
    if(!xcommit_endpoints(s)){
        retire_branch(s->host,s->port,s->route);return 0;
    }
    usb_host_release(s,r);
    return 1;
}
static inline int usb_host_open(XSlot *s,const UINT8 *desc,unsigned available,unsigned alt){
    if(!xlock(s))return 0;
    int ok=usb_host_open_locked(s,desc,available,alt);
    xunlock(s);return ok;
}
static inline int usb_host_close(XSlot *s,unsigned address){
    if(!xlock(s))return 0;
    int ok=usb_host_close_locked(s,address);
    xunlock(s);return ok;
}

static inline int usb_host_queue_pipe(const UsbPipe *p,UsbTransfer *r){
    return usb_host_enqueue(p->owner,p->address,r);
}
static inline int usb_host_stop_pipe(const UsbPipe *p){
    return usb_host_cancel(p->owner,p->address);
}
// The class binding assigns non-overlapping slices of the admitted DMA page.
static inline UsbPipe usb_host_pipe(XSlot *s,unsigned address,unsigned offset,unsigned bytes){
    XRing *r=usb_host_endpoint(s,address);
    if(!r||!r->kind||!bytes||offset>=4096||bytes>4096-offset)return (UsbPipe){0};
    return (UsbPipe){s,s->data+offset,bytes,r->payload,address,r->kind,
                     usb_host_queue_pipe,usb_host_stop_pipe};
}

// BOT commands may use a full page. Keep the trailing status in a separate
// admitted slice outside the controller's endpoint contexts.
static inline UINT8 *usb_host_buffer(XSlot *s){return s->bot?s->bot:s->data;}
static inline UINT8 *usb_host_status(XSlot *s){return s->input+3840;}
static int usb_host_bulk(XSlot *s,int in,UINT8 *a,unsigned len){
    XRing *q=s->bot?s->extra+(in?s->bulk_in:s->bulk_out):in?&s->rx:&s->tx;
    // Flash erase and cache flush can take seconds.
    if(s->retiring)return -1;
    UINT64 p=usb_host_post(q,a,len,channel_deadline(ticks(),10*hz));
    if(!p)return -1;
    xkick(s,q->ep);
    unsigned left=0,code=xtransfer(s,q,q->ep,p,&left);
    int actual=usb_host_actual(code,left,len,in);
    if(actual>=0)return actual;
    s->diag=code;
    if(code==6&&usb_host_clear_halt(s,q)){s->stalls++;return -2;}
    return -1;
}
static inline unsigned usb_host_number(const XSlot *s){return s->host-xhosts+1;}
static int usb_host_hub(XSlot *s,UsbInterface f,unsigned characteristics){
    if(s->retiring||!xring(s->host,&s->rx))return 0;
    UINT32 *slot=xcontext(s,0,0);
    slot[0]|=1<<26;slot[1]|=s->ports<<24;
    if(s->speed==3)slot[2]|=((characteristics>>5)&3)<<16;
    xendpoint(s,&s->rx,f.in,X_INTERRUPT_IN,f.bytes,f.interval);
    return xcommit_endpoints(s);
}
