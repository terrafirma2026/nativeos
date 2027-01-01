// NRD1. Only this private value mailbox crosses the driver boundary.
#ifndef NATIVE_NRD1_H
#define NATIVE_NRD1_H
enum { ND_MAGIC=0x3144524e, ND_ABI=1 };
// Event 3 was ND_COMPLETE. Never reuse it for a different NRD1 event.
enum { ND_IDENTIFY, ND_ATTACH, ND_REQUEST, ND_DETACH=4, ND_USB_DONE, ND_IRQ_READY, ND_IRQ };
enum { ND_EDU=1, ND_PCH, ND_SATA, ND_PCI, ND_USB };
enum { ND_IDLE, ND_IRQ_REQUEST };
typedef struct {
    unsigned magic, abi, event, profile, id, class_rev, generation, input, op, value, state[8];
    char name[25], status[65];
} NativeDriver;
#ifdef __clang__
#pragma GCC visibility push(hidden)
#endif
extern volatile unsigned char __nx_mail[];
extern volatile unsigned __nx_scratch[];
#ifdef __clang__
#pragma GCC visibility pop
#endif
#define ND_MAIL ((volatile NativeDriver *)__nx_mail)
#define driver_state (ND_MAIL->state)
// Optional extension immediately after the original 164-byte NRD1 mailbox.
// ND_PCI receives a standard-field snapshot and IRQ owners get BAR0. ND_EDU receives the
// matched function address, BAR0 location/length and the physical address of
// the 4 KiB scratch page mapped at ND_SCRATCH. The driver owns the EDU BAR
// and performs its own transfers.
typedef struct {unsigned cls, mask, first, last;} NativePciMatch;
enum { ND_PCI_MSI=1, ND_PCI_MSIX=2, ND_PCI_SUBSYSTEM=4 };
typedef struct {
    unsigned command, status, subsystem, flags;
    unsigned address, bar_lo, bar_hi, bar_len, dma_lo, dma_hi;
} NativePciInfo;
typedef struct {NativePciMatch match; NativePciInfo info;} NativePci;
#define ND_PCI_DATA ((volatile NativePci *)(ND_MAIL+1))
#define ND_SCRATCH __nx_scratch

static inline unsigned driver_event(void){return ND_MAIL->event;}
static inline unsigned driver_input(void){return ND_MAIL->input;}
static inline void driver_copy(volatile char *dst,const char *text,unsigned limit){
    unsigned i=0;
    while(text&&i<limit&&text[i]){
        unsigned c=(unsigned char)text[i];
        dst[i++]=c>=32&&c<=126?c:' ';
    }
    dst[i]=0;
}
static inline void driver_bind(unsigned profile,const char *name){
    ND_MAIL->magic=ND_MAGIC;
    ND_MAIL->abi=ND_ABI;
    ND_MAIL->profile=profile;
    ND_MAIL->op=ND_IDLE;
    ND_MAIL->value=0;
    ND_MAIL->status[0]=0;
    driver_copy(ND_MAIL->name,name,24);
}
// Required VID/PID for USB, optional vendor/device filter for PCI.
static inline void driver_match(unsigned vendor,unsigned device){
    if(driver_event()==ND_IDENTIFY)
        ND_MAIL->value=(vendor&0xffffu)|(device<<16);
}
// PCI shares the optional extension space with USB. Request at identify,
// keep device causes masked through attach, then enable on ND_IRQ_READY.
// driver_input() reports the active mode on ND_IRQ_READY and ND_IRQ.
enum { ND_IRQ_MSI=1, ND_IRQ_MSIX=2, ND_IRQ_INTX=4 };
typedef struct {unsigned modes,slots,status,mask;} NativeIrq;
#define ND_IRQ_DATA ((volatile NativeIrq *)(ND_PCI_DATA+1))
static inline void driver_pci_irq(unsigned modes,unsigned slots,unsigned status,unsigned mask){
    if(driver_event()!=ND_IDENTIFY)return;
    ND_MAIL->op=ND_IRQ_REQUEST;
    ND_IRQ_DATA->modes=modes;
    ND_IRQ_DATA->slots=slots;
    ND_IRQ_DATA->status=status;
    ND_IRQ_DATA->mask=mask;
}
// USB addresses include the direction bit. OUT bytes come from scratch
// offsets. IN data is returned at scratch offset zero on ND_USB_DONE.
enum { ND_USB_OK, ND_USB_CANCELLED, ND_USB_ERROR };
enum { ND_USB_DATA_IO, ND_USB_CONTROL, ND_USB_ALTERNATE, ND_USB_CANCEL };
enum { ND_USB_BATCH=16, ND_USB_MAX=65536 };
typedef struct {
    unsigned char address,full;
    unsigned short offset,bytes,tag;
} NativeUsbRequest;
typedef struct {
    unsigned iface,in,out,in_bytes,out_bytes,completed,result,address,bytes;
    unsigned speed,mask,config_bytes,done_op,tag,count,op,service_tag;
    unsigned type,request,value,index,length;
    NativeUsbRequest queue[ND_USB_BATCH];
} NativeUsb;
#define ND_USB_DATA ((volatile NativeUsb *)(ND_PCI_DATA+1))
// During attach only, the interface bitmap follows the config page.
// It includes idle functions with no active endpoints.
static inline int driver_usb_interface(unsigned i){
    return driver_event()==ND_ATTACH&&i<256&&((ND_SCRATCH[1024+(i>>5)]>>(i&31))&1);
}
static inline int driver_usb_active(unsigned address){
    if(!(address&15)||(address&~143u))return 0;
    return !!(ND_USB_DATA->mask&(1u<<(((address&15)<<1)|(address>>7))));
}
static inline int driver_usb_queue(unsigned address,unsigned offset,unsigned bytes,unsigned tag){
    volatile NativeUsb *u=ND_USB_DATA;
    unsigned i=u->count;
    if(i>=ND_USB_BATCH||!driver_usb_active(address)||bytes>ND_USB_MAX||
       offset>=ND_USB_MAX||offset>ND_USB_MAX-bytes||tag>65535)return 0;
    u->queue[i].address=address;u->queue[i].offset=offset;
    u->queue[i].full=bytes==ND_USB_MAX;u->queue[i].bytes=(unsigned short)bytes;u->queue[i].tag=tag;
    u->count=i+1;
    return 1;
}
static inline void driver_usb_transfer(unsigned address,unsigned bytes){
    driver_usb_queue(address,0,bytes,0);
}
static inline int driver_usb_control(unsigned type,unsigned request,unsigned value,
                                     unsigned index,unsigned length,unsigned tag){
    volatile NativeUsb *u=ND_USB_DATA;
    if(u->op||type>255||request>255||value>65535||index>65535||
       length>65535||tag>65535)return 0;
    u->type=type;u->request=request;u->value=value;u->index=index;
    u->length=length;u->service_tag=tag;u->op=ND_USB_CONTROL;
    return 1;
}
static inline int driver_usb_alternate(unsigned iface,unsigned alt,unsigned tag){
    if(iface>255||alt>255||!driver_usb_control(1,11,alt,iface,0,tag))return 0;
    ND_USB_DATA->op=ND_USB_ALTERNATE;
    return 1;
}
static inline int driver_usb_cancel(unsigned address,unsigned tag){
    if(!driver_usb_active(address)||!driver_usb_control(0,0,0,address,0,tag))return 0;
    ND_USB_DATA->op=ND_USB_CANCEL;
    return 1;
}
static inline void driver_pci_class(unsigned cls,unsigned mask){
    if(driver_event()==ND_IDENTIFY){
        ND_PCI_DATA->match.cls=cls;
        ND_PCI_DATA->match.mask=mask;
    }
}
static inline void driver_pci_revision(unsigned first,unsigned last){
    if(driver_event()==ND_IDENTIFY){
        ND_PCI_DATA->match.first=first;
        ND_PCI_DATA->match.last=last;
    }
}
static inline unsigned driver_pci_vendor(void){return ND_MAIL->id&65535u;}
static inline unsigned driver_pci_device(void){return ND_MAIL->id>>16;}
static inline unsigned driver_pci_rev(void){return ND_MAIL->class_rev&255u;}
static inline const volatile NativePciInfo *driver_pci_info(void){return &ND_PCI_DATA->info;}
static inline void driver_status(const char *text){
    driver_copy(ND_MAIL->status,text,64);
}
#endif
