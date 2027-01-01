enum { HW_CORE=32,HW_DIMM=HW_CORE+CPU_LIMIT,HW_PCI=128,HW_PORT=256 };
enum {HW_MONITORS=HW_SYSTEM+1};
#define HW_MONITOR_KEY (1ULL<<40)
_Static_assert(TREE_CAP>=HW_PCI_LIMIT+HW_USB_LIMIT+MODULE_LIMIT+CPU_LIMIT+HW_MONITORS+DISPLAY_MAX,"hardware tree");
static const char device_groups[][21]={"","Computer","Processors","Memory","Display adapters",
    "Network adapters","Storage controllers","USB controllers","Audio","System devices"};
static struct {
    Tree tree;
    unsigned media,outputs,usb,counts[HW_SYSTEM+1];
} manager;
static const UiMonitor *device_monitor(uint64_t key){
    for(unsigned i=0;i<displays.count;i++)
        if(displays.list[i].id==(unsigned)key)return displays.list+i;
    return NULL;
}
static Bounds device_area(Bounds b){
    int w=b.w-SIDE-28;
    return (Bounds){b.x+SIDE+10,b.y+CONTENT_Y+60,clamp_value(w/2,253,480),b.h-CONTENT_Y-96};
}
static Scroll device_scroll(Bounds b){return tree_scroll(&manager.tree,device_area(b));}
// Track expanded groups and folded device paths. Match old USB keys
// against the new slots, so reused slot numbers never inherit a fold.
typedef struct {unsigned groups;uint32_t closed[(HW_PCI_LIMIT+HW_USB_LIMIT+31)/32];} DeviceFolds;
static void device_folds(const Tree *t,DeviceFolds *fold){
    for(int i=0;i<t->count;i++){
        const TreeNode *n=t->nodes+i;
        if(n->key<=HW_MONITORS){
            unsigned bit=1u<<n->key;
            if(n->open)fold->groups|=bit;else fold->groups&=~bit;
        }else if(!n->open&&n->key>=HW_PCI&&n->key<HW_MONITOR_KEY&&tree_branch(t,i)){
            unsigned j=n->key-HW_PCI;
            if(n->key>=HW_PORT){
                unsigned slot=*port_bucket(n->key);
                if(!slot)continue;
                j=HW_PCI_LIMIT+slot-1;
            }
            fold->closed[j/32]|=1u<<(j%32);
        }
    }
}
static void device_branch(Tree *t,unsigned root,const DeviceFolds *fold){
    unsigned depth=2,id=root;
    for(;;){
        unsigned i=id<=hw_tree.board?id-1:(unsigned)HW_PCI_LIMIT+hw_tree.attached[id-hw_tree.board-1];
        uint64_t key=i<HW_PCI_LIMIT?HW_PCI+i:hw_tree.port[i-HW_PCI_LIMIT].key;
        tree_add(t,key,depth,!(fold->closed[i/32]&(1u<<(i%32))));
        if(hw_tree.link[id].first){id=hw_tree.link[id].first;depth++;continue;}
        while(id!=root&&!hw_tree.link[id].next){id=hw_tree.link[id].parent;depth--;}
        if(id==root)return;
        id=hw_tree.link[id].next;
    }
}
// Rebuild the index only on first use and topology changes. Port paths are
// stable across xHCI slot reuse. Preserve open branches and selection.
static void device_refresh(void){
    display_sync();manager.outputs=displays.revision;
    Tree *t=&manager.tree;
    uint64_t selected=tree_value(t);
    topology_sync();
    manager.media=hw_tree.revision;
    manager.usb=hw_tree.count;
    DeviceFolds fold={.groups=(1u<<HW_ROOT)|(1u<<HW_USB)|(1u<<HW_MONITORS)};
    device_folds(t,&fold);
    t->count=0;
    tree_add(t,HW_ROOT,0,(fold.groups>>HW_ROOT)&1);
    for(int g=HW_CPU;g<=HW_SYSTEM;g++){
        int start=t->count;
        tree_add(t,g,1,(fold.groups>>g)&1);
        if(g==HW_CPU){
            for(unsigned i=0;i<hw_topology()->count;i++)tree_add(t,HW_CORE+i,2,0);
        }else if(g==HW_RAM){
            for(unsigned i=0;i<hardware.count;i++)tree_add(t,HW_DIMM+i,2,0);
        }else for(unsigned id=hw_tree.root[g];id;id=hw_tree.link[id].next)
            device_branch(t,id,&fold);
        manager.counts[g]=t->count-start-1;
        if(!manager.counts[g]&&g!=HW_RAM)t->count--;
        if(g==HW_DISPLAY&&displays.count){
            tree_add(t,HW_MONITORS,1,(fold.groups>>HW_MONITORS)&1);
            for(unsigned i=0;i<displays.count;i++)
                tree_add(t,HW_MONITOR_KEY|displays.list[i].id,2,0);
        }
    }
    uint64_t fallback=HW_ROOT;
    if(selected>=HW_MONITOR_KEY)fallback=displays.count?HW_MONITORS:HW_DISPLAY;
    else if(selected>=HW_PORT){
        unsigned host=selected>>28;
        fallback=host<hw_tree.board&&hw_tree.link[host+1].parent?HW_PCI+host:HW_USB;
    }
    tree_restore(t,device_area(desk.windows[APP_SETTINGS].b),selected,fallback);
    desk.dirty=1;
}
static void device_sync(void){
    if(desk.section==SEC_DISPLAY)display_sync();
    if(desk.section==SEC_DEVICES&&(!manager.tree.count||manager.media!=hw_usb_revision()||
                                  manager.outputs!=ui_display_revision()))device_refresh();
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
    statusbar(b,hw_tree.overflow?"USB display limit reached (255 devices)":"Up / Down  Select     Left / Right  Fold or expand     Tab  Settings");
    return 1;
}
