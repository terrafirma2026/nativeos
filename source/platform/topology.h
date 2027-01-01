#pragma once
#include "inventory.h"
#include "drivers/usb/host/route.h"

enum { DEVICE_DETECTED,DEVICE_LINK,DEVICE_NO_LINK,DEVICE_READY,DEVICE_FAILED,DEVICE_RUNNING,DEVICE_STOPPED,
       DEVICE_STARTING,DEVICE_DRAINING,DEVICE_UNBOUND };
typedef struct {
    unsigned id,address,cls,revision,msi,msix,irq,ports;
    unsigned status,parent,dma_bits;
    const char *driver,*reason;
    unsigned generation,store_row; // Zero or a one-based compatible package row.
} PciInfo;
typedef struct {
    unsigned controller,port,route,vid,pid,cls,protocol,ready,ejected,ports,speed,diag,mount,writable;
    uint64_t capacity;
    unsigned interval_us,report_rate;
    const char *format,*driver;
    unsigned boot;
} UsbInfo;
static unsigned hw_pci_count(void);
static PciInfo hw_pci(unsigned);
static unsigned hw_usb_count(void);
static UsbInfo hw_usb(unsigned);

// One-based links. Board functions come first, then attached USB paths.
// Only identity and links are cached. Drivers retain the live records.
typedef struct {uint16_t parent,first,next;} DeviceLink;
enum { PORT_BUCKETS=512 };
_Static_assert(HW_USB_LIMIT<=255 && HW_PCI_LIMIT<=4096,"port index capacity");
static struct {
    unsigned revision,board,count,overflow,valid;
    unsigned cls[HW_PCI_LIMIT];
    DeviceLink link[1+HW_PCI_LIMIT+HW_USB_LIMIT];
    struct {uint64_t key:40,raw:15,hub:1,id:8;} port[HW_USB_LIMIT];
    uint8_t bucket[PORT_BUCKETS],attached[HW_USB_LIMIT];
} hw_tree;

static uint64_t port_key(UsbInfo u){
    return usb_path_key(u.controller,u.port,u.route);
}
// At most 255 slots for 512 buckets. An empty bucket always terminates a probe.
static uint8_t *port_bucket(uint64_t key){
    unsigned i=(key*0x9e3779b97f4a7c15ULL)>>55;
    while(hw_tree.bucket[i]&&hw_tree.port[hw_tree.bucket[i]-1].key!=key)
        i=(i+1)&(PORT_BUCKETS-1);
    return hw_tree.bucket+i;
}
static UsbInfo port_read(unsigned slot){
    UsbInfo u=hw_usb(hw_tree.port[slot].raw);
    return u.port&&port_key(u)==hw_tree.port[slot].key?u:(UsbInfo){0};
}
static UsbInfo port_info(uint64_t key){
    unsigned slot=*port_bucket(key);
    return slot&&hw_tree.port[slot-1].id?port_read(slot-1):(UsbInfo){0};
}
static UsbInfo attached_usb(unsigned i){
    return i<hw_tree.count?port_read(hw_tree.attached[i]):(UsbInfo){0};
}
// Routes shorten at every step. Resolve at most five hubs, including when
// a child was enumerated before its parent. Ignore incomplete detach chains.
static unsigned port_attach(unsigned i){
    if(hw_tree.port[i].id)return hw_tree.board+hw_tree.port[i].id;
    uint64_t key=hw_tree.port[i].key;
    unsigned route=key&0xfffff,parent=(key>>28)+1;
    if(route){
        unsigned hub=*port_bucket((key&~0xfffffULL)|usb_parent(route));
        if(!hub||!hw_tree.port[hub-1].hub)return 0;
        parent=port_attach(hub-1);
        if(!parent)return 0;
    }
    hw_tree.attached[hw_tree.count++]=i;
    hw_tree.port[i].id=hw_tree.count;
    unsigned id=hw_tree.board+hw_tree.count;
    hw_tree.link[id].parent=parent;
    return id;
}
static void topology_sync(unsigned revision){
    unsigned n=hw_pci_count();
    if(hw_tree.valid&&n==hw_tree.board&&revision==hw_tree.revision)return;
    if(!hw_tree.valid||n!=hw_tree.board){
        hw_tree.board=n;
        for(unsigned i=0;i<n;i++){
            PciInfo p=hw_pci(i);
            hw_tree.cls[i]=p.cls;
            hw_tree.link[i+1].parent=p.parent<=n?p.parent:0;
        }
    }
    hw_tree.valid=1;hw_tree.revision=revision;
    hw_tree.count=hw_tree.overflow=0;
    __builtin_memset(hw_tree.bucket,0,sizeof hw_tree.bucket);
    unsigned used=0,raw=hw_usb_count();
    for(unsigned i=0;i<raw;i++){
        UsbInfo u=hw_usb(i);
        uint64_t key=port_key(u);
        if(!key||u.controller>=n)continue;
        if(used==HW_USB_LIMIT||i>=32768){hw_tree.overflow++;continue;}
        uint8_t *bucket=port_bucket(key);
        if(*bucket)continue;
        hw_tree.port[used].key=key;hw_tree.port[used].raw=i;
        hw_tree.port[used].hub=u.cls==9;hw_tree.port[used].id=0;
        *bucket=++used;
    }
    for(unsigned i=0;i<used;i++)port_attach(i);
    unsigned end=n+hw_tree.count;
    for(unsigned i=0;i<=end;i++)hw_tree.link[i].first=0;
    for(unsigned i=end;i;i--){
        DeviceLink *node=hw_tree.link+i,*parent=hw_tree.link+node->parent;
        node->next=parent->first;parent->first=i;
    }
}
