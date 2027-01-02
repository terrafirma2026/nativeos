// The desktop reads hardware through typed snapshots. Only the native
// adapter knows driver structs. The same interface backs host tests.
#include "drivers/pci/names.h"
#include "platform/topology.h"
static const char *device_pci_status(unsigned state){
    static const char names[][14]={
        [DEVICE_DETECTED]="Detected",[DEVICE_LINK]="Link up",[DEVICE_NO_LINK]="No link",
        [DEVICE_READY]="Ready",[DEVICE_FAILED]="Init failed",[DEVICE_RUNNING]="Running",
        [DEVICE_STOPPED]="Stopped",[DEVICE_STARTING]="Starting",[DEVICE_DRAINING]="Draining",
        [DEVICE_UNBOUND]="Unbound"
    };
    return state<sizeof names/sizeof *names?names[state]:"Unknown";
}
static const CpuTopology *hw_topology(void);
static unsigned hw_load(unsigned);
static const char *device_usb_type(UsbInfo u){
    if(u.status&&u.driver)return u.driver;
    if(u.cls==3&&u.protocol==3)return "Keyboard + Mouse";
    if(u.cls==3&&u.protocol==2)return "Mouse";
    if(u.cls==3&&u.protocol==1)return "Keyboard";
    if(u.cls==1)return "USB audio";
    if(u.cls==9)return "Hub";
    if(u.cls==8)return "Storage";
    return "USB device";
}
static char *device_port(char *out,UsbInfo u){
    char *p=number(append_text(out,"Port "),u.port);
    for(unsigned route=u.route;route;route>>=4)p=number(append_text(p,"."),route&15);
    return p;
}
static const char *device_usb_status(UsbInfo u){
    if(u.status)return u.status;
    return u.ejected?"Safe to remove":u.ready?"Ready":"Unbound";
}
static const char *device_usb_driver(UsbInfo u){
    if(u.driver)return u.driver;
    if(!u.ready)return "No Native driver";
    if(u.cls==1)return "USB Audio Class 1";
    if(u.cls==8)return "Mass storage";
    if(u.cls==9)return "USB hub";
    if(u.cls!=3)return "USB";
    if(!u.boot)return "USB HID report";
    if(u.boot==u.protocol)return "USB HID boot";
    return u.boot==1?"HID boot keys / report mouse":"HID report keys / boot mouse";
}
static char *hw_hex(char *p,unsigned value,int digits){
    while(digits--)*p++="0123456789ABCDEF"[(value>>(digits*4))&15];
    *p=0;return p;
}
static char *hw_pair(char *p,unsigned a,unsigned b){
    p=hw_hex(p,a,4);*p++=':';return hw_hex(p,b,4);
}
static char *hw_bdf(char *s,unsigned bdf){
    char *p=hw_hex(s,bdf>>8,2);*p++=':';p=hw_hex(p,bdf>>3&31,2);
    *p++='.';return number(p,bdf&7);
}
#ifdef NATIVE_ARM64
#define HW_BUS "SoC / PCIe"
#define HW_ID "Affinity ID"
static char *hw_address(char *s,unsigned a){
    if(a>=arm_count)return append_text(s,"Unknown");
    uint64_t base=arm_device[a].base;
    if(arm_device[a].id)return hw_bdf(s,arm_device[a].bdf);
    char *p=append_text(s,"0x");
    if(base>>32)p=hw_hex(p,base>>32,2);
    return hw_hex(p,base,8);
}
#else
#define HW_BUS "PCI"
#define HW_ID "APIC ID"
static char *hw_address(char *s,unsigned a){
    return hw_bdf(s,a>>8);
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
