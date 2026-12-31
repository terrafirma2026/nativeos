// Unclaimed USB configurations stay in the slot data page. EP0 requests
// use separate DMA storage so the descriptor tree survives alternate changes.
#include "class.h"
enum { USB_EXTERNAL=256 };
static inline unsigned usb_class_id(const XSlot *s){return s->vid|(s->pid<<16);}
static void usb_class_wake(void *owner){
    XSlot *s=owner;
    if(!s->retiring)s->class_due=s->host->due=1;
}
static void *usb_class_page(void *owner,unsigned pages){
    if(!pages)return xpage(NULL,1);
    XHost *h=((XSlot *)owner)->host;
    UINT8 *p=dma_alloc_aligned32(h->dev->key,pages,0,pages);
    if(p)zero(p,pages*4096);
    return p;
}
static void usb_class_free(void *p){pages_put((UINTN)p);}
// Only admitted, class-owned slices reach this queue.
static int usb_class_queue(const UsbPipe *p,UsbTransfer *r){
    return usb_host_queue(p->owner,p->address,r,1);
}
static void usb_class_scan(unsigned id){
    for(unsigned j=0;j<xhost_count;j++){
        XHost *h=xhosts+j;
        for(unsigned i=0;i<h->used;i++){
            XSlot *s=h->slots_used[i];
            if(s&&(s->cls==USB_EXTERNAL||s->tree)&&usb_class_id(s)==id)usb_class_wake(s);
        }
    }
}
static void usb_class_release(XSlot *s){
    UsbBinding *b=s->external;
    if(!b)return;
    usb_jobs_release(b,usb_class_free);
    pages_put((UINTN)b);s->external=NULL;
}
// Offset zero opens the defaults. A validated interface offset restricts
// the walk to that alternate, without rescanning its siblings.
static int usb_class_open(XSlot *s,UsbBinding *b,unsigned offset){
    const UINT8 *a=b->config;
    unsigned n=usb_word(a+2),number=0,alt=0,selected=0,found=0;
    for(unsigned i=offset?offset:9;i<n;i+=a[i]){
        const UINT8 *p=a+i;
        if(p[1]==4){
            if(offset&&i!=offset)break;
            number=p[2];alt=p[3];
            selected=usb_has(&b->available,number)&&(offset||!alt);
            found|=selected;
        }else if(selected&&p[1]==5&&usb_word(p+4)){
            if(!usb_host_open_locked(s,p,n-i,alt))return 0;
            unsigned ep=usb_dci(p[2]);
            XRing *r=s->extra+ep;
            r->managed=1;
            b->pipe[ep]=(UsbPipe){.owner=s,.address=p[2],.payload=r->payload,.kind=r->kind,
                                  .queue=usb_class_queue,.stop=usb_host_stop_pipe};
            b->iface[ep]=number;
            b->mask|=1u<<ep;
        }
    }
    return found;
}
static int usb_class_close(XSlot *s,UsbBinding *b,unsigned iface){
    for(unsigned mask=b->mask;mask;mask&=mask-1){
        unsigned ep=__builtin_ctz(mask);
        if(iface!=256&&b->iface[ep]!=iface)continue;
        if(!usb_host_close_locked(s,b->pipe[ep].address))return 0;
        b->mask&=~(1u<<ep);b->pipe[ep]=(UsbPipe){0};
    }
    return 1;
}
static int usb_class_alternate(XSlot *s,UsbBinding *b,unsigned iface,unsigned alt){
    if(b->alt[iface]==alt)return 1;
    const UINT8 *a=b->config;
    unsigned i=9,n=usb_word(a+2);
    while(i<n&&(a[i+1]!=4||a[i+2]!=iface||a[i+3]!=alt))i+=a[i];
    if(i>=n)return 0;
    // Change only idle interfaces. Other interfaces can keep streaming.
    for(unsigned mask=b->mask;mask;mask&=mask-1){
        unsigned ep=__builtin_ctz(mask);
        if(b->iface[ep]!=iface)continue;
        XRing *r=s->extra+ep;
        if(r->queue.head||r->queue.first||channel_busy(&r->channel))return 0;
    }
    if(!usb_class_close(s,b,iface)||!usb_class_open(s,b,i)||
       !usb_host_setup(s,(UsbSetup){1,11,alt,iface,0})){
        // Do not publish a partial configuration or reuse uncertain rings.
        retire_branch(s->host,s->port,s->route);
        return 0;
    }
    b->alternates+=!!alt-!!b->alt[iface];
    b->alt[iface]=alt;
    return 1;
}
static void usb_class_run(XSlot *s,UsbBinding *b){
    UsbJob *j=b->service;
    UsbSetup q=b->setup;
    unsigned left=0;
    int ok=0;
    if(j->op==USB_ALTERNATE)ok=usb_class_alternate(s,b,q.index,q.value);
    else if(j->op==USB_CANCEL)ok=usb_pipe_cancel(&b->pipe[usb_dci(q.index)]);
    else ok=xcontrol(s,q.type|(q.request<<8),q.value,q.index,j->request.data,q.length,&left);
    b->service=NULL;
    // Keep the slice pinned after a timeout until Disable Slot succeeds.
    if(s->retiring)return;
    if(left>q.length)ok=0;
    usb_class_done(&j->request,ok?USB_DEV_COMPLETE:USB_DEV_ERROR,ok?q.length-left:0);
}
static int usb_class_probe(XSlot *s){
    UsbBinding *b=s->external;
    if(b){
        // Recover faulted pipes. On unload, fence every outstanding TD
        // before allowing a different driver to reuse the endpoints.
        if(!b->driver&&b->service){
            usb_job_put(b,b->service);b->service=NULL;b->pending--;
        }
        for(unsigned m=b->mask;m&&!s->retiring;m&=m-1){
            unsigned ep=__builtin_ctz(m);
            XRing *r=s->extra+ep;
            if(r->fault||(!b->driver&&r->active))usb_pipe_cancel(b->pipe+ep);
        }
        if(s->retiring)return 0;
        if(b->driver){
            if(b->service)usb_class_run(s,b);
            return b->driver!=NULL;
        }
        if(b->pending)return 0;
    }
    UsbClass *d=usb_class_find(usb_class_id(s));
    if(b&&(!d||d->bound||b->alternates)){
        if(!usb_class_close(s,b,256))return 0;
        // A shared device cannot be reset with SET_CONFIGURATION. Restore
        // only the alternates owned by the departing registration.
        if(b->shared&&b->alternates)for(unsigned i=0;i<256;i++)if(b->alt[i]){
            if(!usb_host_setup(s,(UsbSetup){1,11,0,i,0})){
                retire_branch(s->host,s->port,s->route);return 0;
            }
        }
        usb_class_release(s);b=NULL;
        d=usb_class_find(usb_class_id(s));
    }
    if(!d||d->bound)return 0;
    if(!b||!b->config){
        if(!b)b=s->external=(void *)(UINTN)pages_get(1,0);
        if(!b)return 0;
        *b=(UsbBinding){.owner=s,.config=s->tree?s->tree:s->data,.id=d->id,.speed=s->speed,
                        .available=s->available,.shared=!!s->tree,
                        .allocate=usb_class_page,.wake=usb_class_wake};
        if((!s->tree&&!usb_host_setup(s,(UsbSetup){0,9,s->data[5],0,0}))||
           !usb_class_open(s,b,0)){
            if(!s->retiring&&usb_class_close(s,b,256))usb_class_release(s);
            return 0;
        }
    }
    // Configuration can park. Resolve registration again after the wait.
    d=usb_class_find(b->id);
    if(!d||d->bound||s->retiring)return 0;
    d->bound=b;b->driver=d;
    d->event(d,USB_CLASS_ATTACH);
    return b->driver!=NULL;
}
static int usb_class_discover(XSlot *s,const UsbConfig *cfg){
    if(!s->vid||s->vid==65535)return 0;
    s->available=cfg->interfaces;s->cls=USB_EXTERNAL;
    return usb_class_probe(s);
}
