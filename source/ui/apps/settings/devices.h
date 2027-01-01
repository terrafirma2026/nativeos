#include "drivers/pci/names.h"
#include "drivers/usb/host/route.h"
enum { HW_ROOT=1,HW_CPU,HW_RAM,HW_DISPLAY,HW_NET,HW_STORAGE,HW_USB,HW_SOUND,HW_SYSTEM,
       HW_CORE=32,HW_DIMM=HW_CORE+CPU_LIMIT,HW_PCI=128,HW_PORT=256 };
enum {HW_MONITORS=HW_SYSTEM+1};
#define HW_MONITOR_KEY (1ULL<<40)
_Static_assert(HW_PCI_LIMIT<=4096,"port key fits below monitor keys");
_Static_assert(TREE_CAP>=HW_PCI_LIMIT+HW_USB_LIMIT+MODULE_LIMIT+CPU_LIMIT+HW_MONITORS+DISPLAY_MAX,"hardware tree");
static const char device_groups[][21]={"","Computer","Processors","Memory","Display adapters",
    "Network adapters","Storage controllers","USB controllers","Audio","System devices"};
static struct {
    Tree tree;
    unsigned media,outputs,usb,counts[HW_SYSTEM+1],cached,overflow;
    struct {uint64_t key:40,index:24;} slot[HW_USB_LIMIT];
} manager;
static const UiMonitor *device_monitor(uint64_t key){
    for(unsigned i=0;i<displays.count;i++)
        if(displays.list[i].id==(unsigned)key)return displays.list+i;
    return NULL;
}
static int hardware_group(unsigned cls){
    if((cls>>8)==0x0c03)return HW_USB;
    switch(cls>>16){
    case 1:return HW_STORAGE;
    case 2:return HW_NET;
    case 3:return HW_DISPLAY;
    case 4:return HW_SOUND;
    default:return HW_SYSTEM;
    }
}
// The PCI inventory is stable for this boot. Port and route are only
// unique within their owning controller, including when slot IDs repeat.
static uint64_t port_key(UsbInfo u){return ((uint64_t)u.controller<<28)|(u.port<<20)|u.route;}
// Look up just the requested slot. Verify its path again before display
// in case a device disappeared between the USB event and the next UI tick.
static UsbInfo port_info(uint64_t key){
    for(unsigned i=0;i<manager.cached;i++)if(manager.slot[i].key==key){
        UsbInfo u=hw_usb(manager.slot[i].index);
        if(u.port&&port_key(u)==key)return u;
    }
    return (UsbInfo){0};
}
static Bounds device_area(Bounds b){
    int w=b.w-SIDE-28;
    return (Bounds){b.x+SIDE+10,b.y+CONTENT_Y+60,clamp_value(w/2,253,480),b.h-CONTENT_Y-96};
}
static Scroll device_scroll(Bounds b){return tree_scroll(&manager.tree,device_area(b));}
static void device_usb(Tree *t,unsigned root,unsigned parent,unsigned depth){
    if(depth>USB_HOPS)return;
    for(unsigned i=0;i<manager.cached;i++){
        uint64_t key=manager.slot[i].key;unsigned route=key&0xfffff;
        // The initial lookup matches a controller. Below it the root
        // includes the port, so identical routes on other ports stay separate.
        if(!depth){
            if((key>>28)!=root||route)continue;
        }else if((key>>20)!=root||!route||usb_parent(route)!=parent)continue;
        tree_add(t,key,3+depth,1);manager.usb++;
        device_usb(t,key>>20,route,depth+1);
    }
}
static void device_snapshot(void){
    manager.cached=manager.overflow=0;
    unsigned count=hw_usb_count();
    for(unsigned i=0;i<count;i++){
        UsbInfo u=hw_usb(i);
        if(!u.port)continue;
        if(manager.cached==HW_USB_LIMIT){manager.overflow++;continue;}
        manager.slot[manager.cached].index=i;
        manager.slot[manager.cached++].key=port_key(u);
    }
}
// Rebuild the index only on first use and topology changes. Port paths are
// stable across xHCI slot reuse. Preserve open branches and selection.
static void device_refresh(void){
    display_sync();manager.outputs=displays.revision;
    Tree *t=&manager.tree;
    Tree old=*t;
    uint64_t selected=tree_value(&old);
    manager.media=ui_media();manager.usb=0;t->count=0;
    unsigned char group[HW_PCI_LIMIT];
    unsigned total=hw_pci_count();
    device_snapshot();
    for(unsigned i=0;i<total;i++)group[i]=hardware_group(hw_pci(i).cls);
    tree_add(t,HW_ROOT,0,1);
    for(int g=HW_CPU;g<=HW_SYSTEM;g++){
        int start=t->count;
        tree_add(t,g,1,g==HW_USB);
        if(g==HW_CPU){
            for(unsigned i=0;i<hw_topology()->count;i++)tree_add(t,HW_CORE+i,2,0);
        }else if(g==HW_RAM){
            for(unsigned i=0;i<hardware.count;i++)tree_add(t,HW_DIMM+i,2,0);
        }else for(unsigned i=0;i<total;i++){
            if(group[i]!=g)continue;
            tree_add(t,HW_PCI+i,2,1);
            if(g==HW_USB)device_usb(t,i,0,0);
        }
        manager.counts[g]=t->count-start-1;
        if(!manager.counts[g]&&g!=HW_RAM)t->count--;
        if(g==HW_DISPLAY&&displays.count){
            tree_add(t,HW_MONITORS,1,1);
            for(unsigned i=0;i<displays.count;i++)
                tree_add(t,HW_MONITOR_KEY|displays.list[i].id,2,0);
        }
    }
    uint64_t fallback=selected>=HW_MONITOR_KEY?(displays.count?HW_MONITORS:HW_DISPLAY):
                      selected>=HW_PORT?HW_USB:HW_ROOT;
    tree_restore(t,&old,device_area(desk.windows[APP_SETTINGS].b),fallback);
    desk.dirty=1;
}
static void device_sync(void){
    if(desk.section==SEC_DISPLAY)display_sync();
    if(desk.section==SEC_DEVICES&&(!manager.tree.count||manager.media!=(unsigned)ui_media()||
                                  manager.outputs!=ui_display_revision()))device_refresh();
}
static char *hw_hex(char *p,unsigned value,int digits){
    while(digits--)*p++="0123456789ABCDEF"[(value>>(digits*4))&15];
    *p=0;return p;
}
static char *hw_pair(char *p,unsigned a,unsigned b){
    p=hw_hex(p,a,4);*p++=':';return hw_hex(p,b,4);
}
#ifdef NATIVE_ARM64
#define HW_BUS "SoC / PCIe"
#define HW_ID "Affinity ID"
static char *hw_address(char *s,unsigned a){
    if(a>=arm_count)return append_text(s,"Unknown");
    uint64_t base=arm_device[a].base;
    if(arm_device[a].id){
        char *p=hw_hex(s,base>>8,2);
        return number(append_text(p,":00."),base&7);
    }
    char *p=append_text(s,"0x");
    if(base>>32)p=hw_hex(p,base>>32,2);
    return hw_hex(p,base,8);
}
#else
#define HW_BUS "PCI"
#define HW_ID "APIC ID"
static char *hw_address(char *s,unsigned a){
    char *p=hw_hex(s,a>>16,2);*p++=':';p=hw_hex(p,a>>11&31,2);
    *p++='.';return number(p,a>>8&7);
}
#endif
static const char *device_model(void){return *model_name?model_name:"Computer";}
static const char *device_pci_type(PciInfo p){
#ifdef NATIVE_ARM64
    if(!p.id&&p.address<arm_count)return arm_device[p.address].name;
#endif
    if(p.id==0x816810ec)return "Realtek Ethernet";
    if(p.id==0x24fd8086)return "Intel Wireless";
    if((p.id&65535)==0x8086&&(p.cls>>16)==3)return "Intel Graphics";
    return pci_class_name(p.cls,0);
}
static unsigned device_label(uint64_t key,char *out,unsigned cap){
    char buf[80],*p=buf;
    unsigned color=FG;
    if(key==HW_ROOT)copy_text(p,sizeof buf,device_model());
    else if(key==HW_MONITORS)append_text(p,"Monitors");
    else if(key>=HW_MONITOR_KEY){
        const UiMonitor *m=device_monitor(key);
        append_text(p,m?m->name:"Disconnected");
        color=m&&m->active?GREEN:DESK_DIM;
    }
    else if(key<=HW_SYSTEM)append_text(p,device_groups[key]);
    else if(key<HW_DIMM)number(append_text(p,"CPU "),key-HW_CORE);
    else if(key<HW_PCI){
        MemoryModule *m=hardware.modules+key-HW_DIMM;
        if(*m->slot)append_text(p,m->slot);else number(append_text(p,"Module "),key-HW_DIMM+1);
    }else if(key<HW_PORT){
        PciInfo d=hw_pci(key-HW_PCI);
        const char *name=device_pci_type(d);
        p=append_text(p,name);
        if(same_text(name,"PCI device"))hw_pair(append_text(p,"  "),d.id,d.id>>16);
        if((d.cls>>8)==0x0604||d.cls==0x0c0330)hw_address(append_text(p,"  "),d.address);
        color=d.driver?GREEN:DESK_DIM;
    }else{
        UsbInfo u=port_info(key);
        append_text(append_text(device_port(p,u),"   "),device_usb_type(u));
        color=u.ejected?DESK_DIM:u.ready?GREEN:WARM;
    }
    copy_text(out,cap,buf);return color;
}
#include "properties.h"
static void store_focus(unsigned row);
static unsigned device_package(void){
    uint64_t key=tree_value(&manager.tree);
    return key>=HW_PCI&&key<HW_PORT&&key-HW_PCI<hw_pci_count()?hw_pci(key-HW_PCI).store_row:0;
}
static Bounds device_package_button(Bounds b){
    return (Bounds){b.x+b.w-295,b.y+CONTENT_Y+12,118,BUTTON_H};
}
static int draw_devices(Bounds b){
    int x=b.x+SIDE+18,y=b.y+CONTENT_Y,end=b.x+b.w-18;
    Bounds area=device_area(b);
    if(!body_row){
        char summary[60];
        char *p=number(summary,hw_pci_count());
        p=number(append_text(p," " HW_BUS "   /   "),manager.usb);append_text(p," USB");
        unsigned row=device_package();
        label(x,y+36,end-(row?290:165),23,FG,"Device Manager");
        if(row){
            Bounds btn=device_package_button(b);
            button(btn.x,btn.y,btn.w,"Store  [S]",1);
        }
        label(end-142,y+35,end,16,DESK_DIM,summary);
        box(x,y+49,end-x,1,DESK_EDGE);
        begin_layer();
    }
    if(!tree_draw(&manager.tree,area,device_label))return 0;
    int split=area.x+area.w;
    emit_op(dx(split),dy(area.y),clamp_value(px(1),1,4),dy(area.y+area.h)-dy(area.y),FILL,0,display_color(DESK_EDGE));
    begin_layer();
    device_properties((Bounds){split+18,area.y,end-split-18,area.h},tree_value(&manager.tree));
    statusbar(b,manager.overflow?"USB display limit reached (255 devices)":"Up / Down  Select     Left / Right  Fold or expand     Tab  Settings");
    return 1;
}
