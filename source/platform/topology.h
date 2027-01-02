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
    const char *format,*driver,*status;
    struct BtRadio *radio; // Borrow for this foreground turn only.
    unsigned boot;
} UsbInfo;
static unsigned hw_pci_count(void);
static PciInfo hw_pci(unsigned);
static unsigned hw_usb_revision(void);
static void hw_usb_index(void);
static UsbInfo hw_usb(unsigned ref);

// Board functions precede USB paths. Zero terminates every chain.
enum { HW_ROOT=1,HW_CPU,HW_RAM,HW_DISPLAY,HW_NET,HW_STORAGE,HW_USB,HW_SOUND,HW_SYSTEM };
typedef struct {unsigned parent:9,first:9,next:9;} DeviceLink;
enum { PORT_BUCKETS=512 };
_Static_assert(HW_USB_LIMIT<=255 && HW_PCI_LIMIT<=128,"device link capacity");
_Static_assert(sizeof(DeviceLink)==4,"device link layout");
static struct {
    unsigned revision,board,count,overflow,valid,used;
    uint8_t root[HW_SYSTEM+1];
    DeviceLink link[1+HW_PCI_LIMIT+HW_USB_LIMIT];
    // 7 controller bits + 8 root port bits + 20 route bits. The live
    // reference holds a backend, host and slot, never a borrowed pointer.
    struct {uint64_t key:35,ref:18,hub:1,id:8;} port[HW_USB_LIMIT];
    uint8_t bucket[PORT_BUCKETS],attached[HW_USB_LIMIT];
} hw_tree;

static unsigned bus_group(unsigned cls){
    if((cls>>8)==0x0c03)return HW_USB;
    switch(cls>>16){
    case 1:return HW_STORAGE;
    case 2:return HW_NET;
    case 3:return HW_DISPLAY;
    case 4:return HW_SOUND;
    default:return HW_SYSTEM;
    }
}
// Group board roots once, preserving discovery order.
static void board_index(unsigned n){
    __builtin_memset(hw_tree.root,0,sizeof hw_tree.root);
    hw_tree.board=n;hw_tree.valid=1;
    for(unsigned id=n;id;id--){
        PciInfo p=hw_pci(id-1);
        hw_tree.link[id].parent=p.parent<=n?p.parent:0;
        if(hw_tree.link[id].parent)continue;
        unsigned g=bus_group(p.cls);
        hw_tree.link[id].next=hw_tree.root[g];hw_tree.root[g]=id;
    }
}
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
static void port_add(unsigned ref,unsigned controller,unsigned port,unsigned route,int hub){
    if(controller>=hw_tree.board)return;
    uint64_t key=usb_path_key(controller,port,route);
    if(!key)return;
    uint8_t *bucket=port_bucket(key);
    if(*bucket)return;
    if(hw_tree.used==HW_USB_LIMIT){hw_tree.overflow++;return;}
    unsigned i=hw_tree.used++;
    hw_tree.port[i].key=key;hw_tree.port[i].ref=ref;
    hw_tree.port[i].hub=hub;hw_tree.port[i].id=0;
    *bucket=i+1;
}
static UsbInfo port_read(unsigned slot){
    UsbInfo u=hw_usb(hw_tree.port[slot].ref);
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
    hw_tree.link[id]=(DeviceLink){.parent=parent};
    return id;
}
static void topology_sync(void){
    unsigned revision=hw_usb_revision(),n=hw_pci_count();
    if(hw_tree.valid&&n==hw_tree.board&&revision==hw_tree.revision)return;
    if(!hw_tree.valid||n!=hw_tree.board)board_index(n);
    hw_tree.revision=revision;
    hw_tree.count=hw_tree.used=hw_tree.overflow=0;
    __builtin_memset(hw_tree.bucket,0,sizeof hw_tree.bucket);
    hw_usb_index();
    for(unsigned i=0;i<hw_tree.used;i++)port_attach(i);
    // USB records were cleared on attachment. Reset only the board heads.
    for(unsigned i=1;i<=n;i++)hw_tree.link[i].first=0;
    for(unsigned i=n+hw_tree.count;i;i--){
        DeviceLink *node=hw_tree.link+i;
        if(!node->parent)continue;
        DeviceLink *parent=hw_tree.link+node->parent;
        node->next=parent->first;parent->first=i;
    }
}
