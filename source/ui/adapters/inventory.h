// The desktop reads hardware through typed snapshots. Only the native
// adapter knows driver structs. The same interface backs host tests.
#include "platform/inventory.h"
enum { DEVICE_DETECTED,DEVICE_LINK,DEVICE_NO_LINK,DEVICE_READY,DEVICE_FAILED,DEVICE_RUNNING,DEVICE_STOPPED,
       DEVICE_STARTING,DEVICE_DRAINING,DEVICE_UNBOUND };
static const char *device_pci_status(unsigned state){
    static const char names[][14]={
        [DEVICE_DETECTED]="Detected",[DEVICE_LINK]="Link up",[DEVICE_NO_LINK]="No link",
        [DEVICE_READY]="Ready",[DEVICE_FAILED]="Init failed",[DEVICE_RUNNING]="Running",
        [DEVICE_STOPPED]="Stopped",[DEVICE_STARTING]="Starting",[DEVICE_DRAINING]="Draining",
        [DEVICE_UNBOUND]="Unbound"
    };
    return state<sizeof names/sizeof *names?names[state]:"Unknown";
}
typedef struct {
    unsigned id,address,cls,revision,msi,msix,irq,ports;
    unsigned status;
    const char *driver,*reason;
    unsigned generation,store_row; // Zero or a one-based compatible package row.
} PciInfo;
typedef struct {
    unsigned controller,port,route,vid,pid,cls,protocol,ready,ejected,ports,speed,diag,mount,writable;
    uint64_t capacity;
    unsigned interval_us,report_rate;
    const char *format;
    unsigned boot;
} UsbInfo;
static unsigned hw_pci_count(void);
static const CpuTopology *hw_topology(void);
static unsigned hw_load(unsigned);
static PciInfo hw_pci(unsigned);
static unsigned hw_usb_count(void);
static UsbInfo hw_usb(unsigned);

static const char *device_usb_type(UsbInfo u){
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
    return u.ejected?"Safe to remove":u.ready?"Ready":"Unbound";
}
