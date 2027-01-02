// Unclaimed USB configurations stay in the slot data page. EP0 requests
// use separate DMA storage so the descriptor tree survives alternate changes.
#include "../class.h"
enum { USB_EXTERNAL=256 };
static inline unsigned usb_class_id(const XSlot *s){return s->vid|(s->pid<<16);}
static void usb_class_wake(void *owner){
    XSlot *s=owner;
    if(!s->retiring){s->class_due=1;xdeadline(s->host,1);}
}
static void *usb_class_page(void *owner,unsigned pages){
    if(!pages)return xpage(NULL,1);
    XHost *h=((XSlot *)owner)->host;
    UINT8 *p=dma_alloc_aligned32(h->dev->key,pages,0,pages);
    if(p)zero(p,pages*4096);
    return p;
}
static void usb_class_free(void *p){pages_put((UINTN)p);}
#include "../classes/builtin.h"
// Only admitted, class-owned slices reach this queue.
static int usb_class_queue(void *owner,unsigned ep,UsbTransfer *t){
    XSlot *s=owner;
    XRing *r=s->extra+ep;
    return !s->retiring&&r->managed&&usb_host_queue(s,r,t);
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
    if(b->builtin)usb_class_free(b->builtin);
    pages_put((UINTN)b);s->external=NULL;
}
// Open every default interface or just the selected alternate.
static int usb_class_open(XSlot *s,UsbBinding *b,const UINT8 *only){
    const UINT8 *end=b->config+usb_word(b->config+2),*iface=NULL;
    unsigned add=0,found=0;
    for(const UINT8 *p=only?only:b->config+9;p<end;p+=p[0]){
        if(p[1]==4){
            if(only&&p!=only)break;
            iface=(only||!p[3])&&usb_has(&b->available,p[2])?p:NULL;
            found|=iface!=NULL;
        }else if(iface&&p[1]==5&&usb_word(p+4)){
            unsigned ep=usb_host_stage(s,&add,p,end-p,iface[3]);
            if(!ep){usb_host_discard(s,add);return 0;}
            XRing *r=s->extra+ep;
            r->managed=1;
            b->endpoint[ep]=(UsbClassEndpoint){r->payload,r->kind,iface[2]};
        }
    }
    if(!found||!usb_host_commit(s,add))return 0;
    b->mask|=add;
    return 1;
}
static int usb_class_close(XSlot *s,UsbBinding *b,unsigned iface){
    unsigned drop=b->mask;
    if(iface!=256)for(unsigned m=drop;m;m&=m-1){
        unsigned ep=__builtin_ctz(m);
        if(b->endpoint[ep].iface!=iface)drop&=~(1u<<ep);
    }
    if(!usb_host_drop(s,drop))return 0;
    b->mask&=~drop;
    return 1;
}
static int usb_class_alternate(XSlot *s,UsbBinding *b,unsigned iface,unsigned alt){
    if(b->alt[iface]==alt)return 1;
    const UINT8 *p=usb_alt(b->config,iface,alt);
    if(!p)return 0;
    // Preflight the whole interface before touching any of its rings.
    if(!usb_class_close(s,b,iface))return 0;
    if(!usb_class_open(s,b,p)||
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
    else if(j->op==USB_CANCEL)ok=usb_host_cancel(s,q.index);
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
            unsigned a=usb_address_from_dci(ep);
            if(b->driver&&b->service&&b->service->op==USB_CANCEL&&b->setup.index==a)continue;
            if(r->fault){
                if(b->driver&&xresume_td(s,r))continue;
                s->diag=r->fault;
            }
            if(r->fault||(!b->driver&&r->active))usb_host_cancel(s,a);
        }
        if(s->retiring)return 0;
        if(b->driver){
            if(b->service)usb_class_run(s,b);
            if(!s->retiring&&usb_radio(b->driver))bt_load(b->driver);
            return b->driver!=NULL;
        }
        if(b->pending)return 0;
    }
    unsigned id=usb_class_id(s);
    UsbClass *d=usb_class_find(id);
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
        d=usb_class_find(id);
        if(!d)return 0;
    }
    const UINT8 *config=s->tree?s->tree:s->data;
    unsigned kind=usb_builtin_kind(id,config);
    if(d?d->bound!=NULL:!kind)return 0;
    if(!b||!b->config){
        if(!b)b=s->external=(void *)(UINTN)pages_get(1,0);
        if(!b)return 0;
        *b=(UsbBinding){.owner=s,.config=config,.id=id,.speed=s->speed,
                        .available=s->available,.shared=!!s->tree,
                        .allocate=usb_class_page,.wake=usb_class_wake};
        if((!s->tree&&!usb_host_setup(s,(UsbSetup){0,9,s->data[5],0,0}))||
           !usb_class_open(s,b,NULL)){
            if(!s->retiring&&usb_class_close(s,b,256))usb_class_release(s);
            return 0;
        }
    }
    // Configuration can park. Resolve registration again after the wait.
    d=usb_class_find(b->id);
    if(!d&&kind&&!s->retiring&&!b->builtin)d=usb_builtin_create(b,kind);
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
