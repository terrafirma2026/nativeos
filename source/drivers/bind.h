#include "usb/host/bind.h"
// The platform sets up memory and interrupt routing before these phases.
static void drivers_probe(void){
    wifi_probe();
    audio_probe();
}
static void drivers_attach_usb(void){
    usb_online(devices,pci_first(PCI_SERIAL_BUS),0);
}
static void drivers_attach(void){
    ether_bind();
    drivers_attach_usb();
}
static XHost *xhost_for(const Device *d){
    if(!d||d->class_rev>>8!=0x0c0330)return NULL;
    return xhost_at(d-devices);
}
// Shared by the local PCI loader and Device Manager. Inspect live owners
// without touching the bus or re-running a probe during a paint.
enum { DRIVER_FREE,DRIVER_GPU,DRIVER_NET,DRIVER_DISK,DRIVER_USB,DRIVER_WIFI,DRIVER_HDA };
typedef struct {unsigned kind;const char *name;XHost *usb;} DriverBinding;
static DriverBinding driver_builtin(const Device *d){
#ifdef NATIVE_OUTPUT
    const char *gpu=gpu_name(d);
    if(gpu)return (DriverBinding){DRIVER_GPU,gpu,NULL};
#endif
    if(nic_key&&d->key==nic_key)return (DriverBinding){DRIVER_NET,virt.common?"VirtIO net":"RTL8168H",NULL};
    if(d->key==nv.pci&&d->id==nv.id){
#ifdef NATIVE_PORTABLE
        if(ahci.selected)return (DriverBinding){DRIVER_DISK,"Native AHCI",NULL};
#endif
        return (DriverBinding){DRIVER_DISK,"Native NVMe",NULL};
    }
    XHost *hc=xhost_for(d);
    if(hc)return (DriverBinding){DRIVER_USB,"Native xHCI",hc};
    if(radio_owns(d))return (DriverBinding){DRIVER_WIFI,radio->name,NULL};
    if((d->class_rev>>16)==0x0403)return (DriverBinding){.kind=DRIVER_HDA};
    return (DriverBinding){0};
}
static int module_reserved(const Device *d){
    return !d||driver_builtin(d).kind!=DRIVER_FREE;
}
