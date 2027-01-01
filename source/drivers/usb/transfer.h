// Shared USB wire types and caller-owned queues. IN and OUT are host-relative.
#pragma once
#include <stdint.h>

enum { USB_PIPE_CONTROL, USB_PIPE_ISO, USB_PIPE_BULK, USB_PIPE_INTERRUPT };
static inline unsigned usb_dci(unsigned address){return ((address&15)<<1)|(address>>7);}
static inline unsigned usb_address_from_dci(unsigned ep){return (ep>>1)|((ep&1)<<7);}
static inline unsigned usb_word(const uint8_t *p){return p[0]|((unsigned)p[1]<<8);}
static inline int usb_valid_ep(unsigned a){return !(a&~0x8fu)&&(a&15);}
static inline int usb_config_header(const uint8_t *a,unsigned n){
    return a&&n>=9&&a[0]==9&&a[1]==2&&usb_word(a+2)==n&&a[4]&&a[5]&&(a[7]&0x9f)==0x80;
}
// Only walk complete, validated configuration trees.
static inline const uint8_t *usb_alt(const uint8_t *cfg,unsigned iface,unsigned alt){
    const uint8_t *end=cfg+usb_word(cfg+2);
    for(const uint8_t *p=cfg+9;p<end;p+=p[0])
        if(p[1]==4&&p[2]==iface&&p[3]==alt)return p;
    return 0;
}
// Both callers bound bulk by the DMA window. Periodic IN audio needs
// the complete service payload, even if the device returns a short packet.
static inline int usb_host_size(unsigned kind,unsigned payload,unsigned ep,unsigned bytes){
    if(kind==USB_PIPE_ISO&&(ep&1))return bytes==payload;
    return kind==USB_PIPE_BULK||bytes<=payload;
}
// USB 2.0 table 9-14. The upper bits encode additional transactions, not bytes.
// Negative means invalid. Zero is a disabled ISO endpoint in alternate zero.
static inline int usb_payload(const uint8_t *p,int high,unsigned alt,unsigned limit){
    unsigned t=p[3]&3,w=usb_word(p+4),n=w&2047,m=1+(w>>11),interval=p[6];
    if(!usb_valid_ep(p[2])||!t||m>limit||m>3)return -1;
    if(t==USB_PIPE_ISO){
        if((p[3]&192)||(p[3]&48)==48||!interval||interval>16)return -1;
        if(!alt)return w?-1:0;
    }else if(p[3]&252)return -1;
    if(!n)return -1;
    if(t==USB_PIPE_BULK)return (high?w==512:w==8||w==16||w==32||w==64)?(int)w:-1;
    if(t==USB_PIPE_INTERRUPT&&(!interval||(high&&interval>16)||(!alt&&w>64)))return -1;
    if(!high)return w<=(t==USB_PIPE_ISO?1023:64)?(int)w:-1;
    if(n>1024||(m>1&&interval!=1)||(m==2&&n<513)||(m==3&&n<683))return -1;
    return n*m;
}
// Shared host/peripheral SuperSpeed descriptor pair. The caller checks
// the enclosing interface. Streams require an explicit backend opt-in.
typedef struct {unsigned packet,burst,mult,payload,interval;} UsbEndpointPlan;
static inline int usb_super_plan(UsbEndpointPlan *plan,const uint8_t *p,unsigned n,unsigned alt){
    if(n<7||p[0]<7||p[0]>n||p[1]!=5||!usb_valid_ep(p[2]))return 0;
    unsigned kind=p[3]&3,w=usb_word(p+4);
    *plan=(UsbEndpointPlan){.packet=w};
    if(n-p[0]<6||!kind||w>1024)return 0;
    const uint8_t *c=p+p[0];
    if(c[0]!=6||c[1]!=48||c[2]>15)return 0;
    plan->burst=c[2];
    unsigned bytes=usb_word(c+4);
    if(kind==USB_PIPE_BULK){
        if(w!=1024||p[3]!=2||c[3]>16||bytes)return 0;
        plan->payload=w;
    }else{
        if(!p[6]||p[6]>16)return 0;
        if(kind==USB_PIPE_ISO){
            if((p[3]&192)||(p[3]&48)==48||c[3]>2)return 0;
            if(!alt)return !w&&!bytes&&!c[2]&&!c[3];
            plan->mult=c[3];
        }else if(p[3]!=3||c[3]||(!alt&&(w>64||c[2])))return 0;
        if(!bytes||bytes>w*(c[2]+1)*(plan->mult+1))return 0;
        plan->payload=bytes;
    }
    return 1;
}
enum UsbDeviceEvent {
    USB_DEV_RESET, USB_DEV_SPEED, USB_DEV_CONFIG, USB_DEV_INTERFACE,
    USB_DEV_COMPLETE, USB_DEV_CANCELLED, USB_DEV_ERROR, USB_DEV_HALT,
    USB_DEV_SUSPEND, USB_DEV_RESUME, USB_DEV_DETACH
};
typedef struct {
    uint8_t type,request;
    uint16_t value,index,length;
} UsbSetup;

typedef struct UsbTransfer UsbTransfer;
struct UsbTransfer {
    uint8_t *data;
    unsigned bytes;
    void (*done)(UsbTransfer *,enum UsbDeviceEvent,unsigned actual);
    void *context;
    // Private from acceptance until done. A cancelled chain needs no per-node walk.
    UsbTransfer *next;
    uint8_t queued,result;
    unsigned actual;
};
typedef struct UsbQueue UsbQueue;
struct UsbQueue {
    UsbTransfer *head,*tail;
    UsbTransfer *first,*last; // completions awaiting their owner's foreground turn
    UsbQueue *next;
};
typedef struct {UsbQueue *first,*last;} UsbDispatch;

static inline void usb_queue_append(UsbQueue *q,UsbTransfer *r){
    r->queued=1;r->next=0;r->result=USB_DEV_CANCELLED;r->actual=0;
    if(q->tail)q->tail->next=r;
    else q->head=r;
    q->tail=r;
}
static inline int usb_queue_push(UsbQueue *q,UsbTransfer *r){
    if(!r||r->queued||!r->done||!r->data)return 0;
    usb_queue_append(q,r);
    return 1;
}
static inline void usb_ready_append(UsbDispatch *d,UsbQueue *q){
    q->next=0;
    if(d->last)d->last->next=q;
    else d->first=q;
    d->last=q;
}
// A successful head retires alone. On stop splice the whole chain after DMA
// quiescence. Only the head may have a hardware error, the rest stay cancelled.
static inline void usb_queue_retire(UsbDispatch *d,UsbQueue *q,enum UsbDeviceEvent result,unsigned actual){
    UsbTransfer *r=q->head;
    if(!r)return;
    r->result=result;r->actual=actual;
    if(q->last)q->last->next=r;
    else{q->first=r;usb_ready_append(d,q);}
    if(result==USB_DEV_COMPLETE){
        q->head=r->next;r->next=0;
        if(!q->head)q->tail=0;
        q->last=r;
    }else{
        q->last=q->tail;
        q->head=q->tail=0;
    }
}
// Rotate endpoints after each callback. A large storage cancellation cannot
// occupy every turn. Unlink first so the owner can reuse a completed request.
enum { USB_CALLBACK_BUDGET=8 };
static inline int usb_dispatch(UsbDispatch *d){
    for(unsigned n=0;d->first&&n<USB_CALLBACK_BUDGET;n++){
        UsbQueue *q=d->first;
        d->first=q->next;
        if(!d->first)d->last=0;
        UsbTransfer *r=q->first;
        q->first=r->next;
        if(q->first)usb_ready_append(d,q);
        else{q->last=0;q->next=0;}
        r->next=0;r->queued=0;
        r->done(r,r->result,r->actual);
    }
    return d->first!=0;
}
