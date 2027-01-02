// Registration is cold. Data callbacks use the live binding directly.
// Requests and DMA storage belong to the attachment, even after unload.
#pragma once
#include "transfer.h"
#include "interfaces.h"
typedef struct UsbClass UsbClass;
typedef struct UsbJob UsbJob;
typedef struct UsbBinding UsbBinding;
enum { USB_CLASS_ATTACH,USB_CLASS_DONE,USB_CLASS_DETACH };
enum { USB_DATA,USB_CONTROL,USB_ALTERNATE,USB_CANCEL };
enum { USB_JOB_BYTES=65536, USB_BUCKETS=11, USB_INLINE_JOBS=52 };
struct UsbJob {
    UsbTransfer request;
    UsbJob *page;
    uint16_t tag;
    uint8_t address,bucket,op;
};
enum { USB_BLOCK_JOBS=(4096-sizeof(void *))/sizeof(UsbJob) };
typedef struct UsbJobBlock {
    struct UsbJobBlock *previous;
    UsbJob jobs[USB_BLOCK_JOBS];
} UsbJobBlock;
_Static_assert(sizeof(UsbJobBlock)<=4096,"USB request block");
// The endpoint index encodes address and direction. The binding owns the
// DMA pool and transport, so each endpoint needs only its transfer rules.
typedef struct { uint16_t payload; uint8_t kind,iface; } UsbClassEndpoint;
struct UsbBinding {
    UsbClass *driver;
    UsbClass *builtin; // Private instance retained until slot DMA retires.
    const uint8_t *config;
    UsbInterfaces available;
    unsigned id,speed,mask,pending,alternates,shared;
    uint8_t alt[256];
    UsbClassEndpoint endpoint[32];
    UsbJob *pages,*free[USB_BUCKETS],*completed,*service;
    uint8_t *next[USB_BUCKETS];
    UsbJobBlock *overflow;
    unsigned used;
    UsbSetup setup;
    void *owner;
    void *(*allocate)(void *,unsigned);
    void (*wake)(void *);
    UsbJob local[USB_INLINE_JOBS];
};
_Static_assert(sizeof(UsbBinding)<=4096,"USB binding page");
struct UsbClass {
    unsigned id;
    void *context;
    void (*event)(UsbClass *,unsigned);
    UsbBinding *bound;
    UsbClass *next;
    const char *name;
};
static UsbClass *usb_classes;
static void usb_class_scan(unsigned id);
static inline UsbClass *usb_class_find(unsigned id){
    for(UsbClass *d=usb_classes;d;d=d->next)if(d->id==id)return d;
    return 0;
}
static inline int usb_class_register(UsbClass *d){
    if(!d||!d->event||!d->id||d->bound||usb_class_find(d->id))return 0;
    d->next=usb_classes;usb_classes=d;
    usb_class_scan(d->id);
    return 1;
}
static inline void usb_class_detach(UsbBinding *b){
    UsbClass *d=b->driver;
    if(!d)return;
    b->driver=0;d->bound=0;
    d->event(d,USB_CLASS_DETACH);
}
static inline void usb_class_unregister(UsbClass *d){
    if(d->bound&&d->bound->builtin==d){
        UsbBinding *b=d->bound;
        usb_class_detach(b);
        b->wake(b->owner);
        return;
    }
    UsbClass **link=&usb_classes;
    while(*link&&*link!=d)link=&(*link)->next;
    if(!*link)return;
    *link=d->next;d->next=0;
    if(d->bound)usb_class_detach(d->bound);
    usb_class_scan(d->id);
}
// Job records stay in CPU memory. Only the payload goes to the device.
// The first job of each allocation links it for teardown after DMA stops.
static inline void usb_job_put(UsbBinding *b,UsbJob *j){
    j->request.next=(UsbTransfer *)b->free[j->bucket];
    b->free[j->bucket]=j;
}
static __attribute__((cold)) UsbJob *usb_job_new(UsbBinding *b,unsigned k){
    if(b->used==(b->overflow?USB_BLOCK_JOBS:USB_INLINE_JOBS)){
        UsbJobBlock *block=b->allocate(b->owner,0);
        if(!block)return 0;
        block->previous=b->overflow;b->overflow=block;b->used=0;
    }
    UsbJob *j=(b->overflow?b->overflow->jobs:b->local)+b->used;
    unsigned stride=64u<<k;
    uint8_t *p=b->next[k];
    if(!p){
        p=b->allocate(b->owner,stride<4096?1:stride/4096);
        if(!p)return 0;
        j->page=b->pages;b->pages=j;
    }
    b->next[k]=((uintptr_t)(p+stride)&4095)?p+stride:0;
    b->used++;
    j->bucket=k;j->request.data=p;
    return j;
}
static UsbJob *usb_job_get(UsbBinding *b,unsigned bytes){
    if(bytes>USB_JOB_BYTES)return 0;
    // Bucket 0 holds 0..64 bytes. Bucket 10 holds 32769..65536.
    unsigned k=bytes<=64?0:32-__builtin_clz(bytes-1)-6;
    UsbJob *j=b->free[k];
    if(j)b->free[k]=(UsbJob *)j->request.next;
    else if(!(j=usb_job_new(b,k)))return 0;
    j->request=(UsbTransfer){.data=j->request.data,.bytes=bytes,.context=b};
    return j;
}
static inline void usb_jobs_release(UsbBinding *b,void (*release)(void *)){
    for(UsbJob *j=b->pages;j;j=j->page)release(j->request.data);
    while(b->overflow){
        UsbJobBlock *block=b->overflow;
        b->overflow=block->previous;
        release(block);
    }
}
static void usb_class_done(UsbTransfer *r,enum UsbDeviceEvent event,unsigned actual){
    UsbBinding *b=r->context;
    UsbJob *j=(void *)r;
    r->result=event;r->actual=actual;
    b->pending--;
    b->completed=j;
    if(b->driver)b->driver->event(b->driver,USB_CLASS_DONE);
    b->completed=0;
    usb_job_put(b,j);
    if(!b->driver&&!b->pending)b->wake(b->owner);
}
static int usb_class_queue(void *owner,unsigned ep,UsbTransfer *r);
static inline unsigned usb_class_limit(const UsbClassEndpoint *p){
    return p->kind==USB_PIPE_BULK?USB_JOB_BYTES:p->payload;
}
static inline int usb_class_owns(const UsbBinding *b,unsigned address){
    return usb_valid_ep(address)&&(b->mask&(1u<<usb_dci(address)));
}
// Fill a framed OUT request directly in its DMA slot. Commit in the same
// foreground turn. Commit consumes the job even if the host rejects it.
static UsbJob *usb_class_prepare(UsbBinding *b,unsigned address,unsigned bytes,unsigned tag){
    if(!b||!b->driver||!usb_class_owns(b,address)||tag>65535)return 0;
    unsigned ep=usb_dci(address);
    const UsbClassEndpoint *p=b->endpoint+ep;
    if(b->service&&((b->service->op==USB_ALTERNATE&&b->setup.index==p->iface)||
       (b->service->op==USB_CANCEL&&b->setup.index==address)))return 0;
    if(!usb_host_size(p->kind,p->payload,ep,bytes))return 0;
    UsbJob *j=usb_job_get(b,bytes);
    if(!j)return 0;
    j->address=address;j->tag=tag;j->op=USB_DATA;
    j->request.done=usb_class_done;
    return j;
}
static int usb_class_commit(UsbJob *j){
    UsbBinding *b=j->request.context;
    if(!usb_class_queue(b->owner,usb_dci(j->address),&j->request)){usb_job_put(b,j);return 0;}
    b->pending++;
    return 1;
}
static int usb_class_submit(UsbBinding *b,unsigned address,unsigned bytes,unsigned tag,const uint8_t *src){
    unsigned out=(address&128)?0:bytes;
    if(out&&!src)return 0;
    UsbJob *j=usb_class_prepare(b,address,bytes,tag);
    if(!j)return 0;
    if(out)__builtin_memcpy(j->request.data,src,out);
    return usb_class_commit(j);
}
// EP0 and changes to the endpoint set are serialized on the topology task.
// Never park the foreground callback or retain pointers into the driver.
static int usb_class_service(UsbBinding *b,unsigned op,UsbSetup q,unsigned tag,const uint8_t *src){
    if(!b||!b->driver||b->service||tag>65535)return 0;
    if(op==USB_CONTROL){
        // Configuration, address, endpoint state and alternates belong to the host.
        if((q.type&96)==96||(!(q.type&96)&&!(q.type&128)))return 0;
        unsigned target=q.type&31,index=q.index&255;
        if(target==1){
            if(!usb_has(&b->available,index))return 0;
        }else if(target==2){
            if(!usb_class_owns(b,index))return 0;
        }else if(b->shared)return 0;
    }else if(op==USB_ALTERNATE){
        if(q.length||!usb_has(&b->available,q.index)||q.value>255)return 0;
    }else if(op!=USB_CANCEL||q.length||!usb_class_owns(b,q.index))return 0;
    if(!(q.type&128)&&q.length&&!src)return 0;
    UsbJob *j=usb_job_get(b,q.length);
    if(!j)return 0;
    j->op=op;j->tag=tag;j->address=op==USB_CANCEL?q.index:q.type&128;
    if(!(q.type&128)&&q.length)__builtin_memcpy(j->request.data,src,q.length);
    b->service=j;b->setup=q;b->pending++;
    b->wake(b->owner);
    return 1;
}
