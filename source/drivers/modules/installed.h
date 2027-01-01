// Only an explicit local install creates a snapshot. Never execute a file
// simply because it appeared in Home, on removable media or over SFTP.
#include "format.h"
extern int ws_driver_scan(uint8_t *,unsigned);
extern unsigned ws_driver_read(unsigned,uint8_t *,unsigned);
extern int ws_driver_write(unsigned,const uint8_t *,unsigned);
extern void boot_image_sha256(const uint8_t *,uintptr_t,uint8_t *);
typedef struct {
    uint8_t digest[32];
    uint32_t key,id,class_rev;
    uint8_t file[NX64_CAP];
} InstalledDriver;
// PCI keys are nonzero. Tag USB snapshots separately and match by VID/PID.
enum { USB_SNAPSHOT=0x55534231u, DRIVER_HEADER=offsetof(InstalledDriver,file),DRIVER_PAGES=(sizeof(InstalledDriver)+4095)/4096 };
static struct {
    uint8_t present[MAX_DEVICES];
    uint64_t key[MAX_DEVICES];
    int ready;
} installed_drivers;

static void driver_restore(void){
#ifdef NATIVE_ARM64
    if(portable_live()||!ws_ready())return;
#else
#ifdef NATIVE_PORTABLE
    if(live_mode)return;
#endif
    if(!ws_ready()||!lab_enabled)return;
#endif
    zero((uint8_t *)&installed_drivers,sizeof installed_drivers);
    installed_drivers.ready=ws_driver_scan(installed_drivers.present,MAX_DEVICES);
    if(!installed_drivers.ready)return;
    modules.locked=1;
    InstalledDriver *r=NULL;
    for(unsigned i=0;i<MAX_DEVICES;i++){
        if(!installed_drivers.present[i])continue;
        if(!r)r=(void *)(uintptr_t)pages_get(DRIVER_PAGES,0);
        if(!r)break;
        unsigned n=ws_driver_read(i+1,(uint8_t *)r,sizeof *r),entry;
        if(n<=DRIVER_HEADER||!firmware_sha256((uint8_t *)&r->key,n-32,r->digest)||
           !driver_image(r->file,n-DRIVER_HEADER,&entry))continue;
        unsigned usb=!r->key&&r->class_rev==USB_SNAPSHOT?r->id:0;
        installed_drivers.key[i]=usb?(uint64_t)usb<<32:r->key;
#ifdef NATIVE_USB_MODULES
        if(!usb)continue;
        Device *d=NULL;
#else
        Device *d=usb?NULL:pci_device(r->key);
        if(!usb&&(!d||d->id!=r->id||d->class_rev!=r->class_rev||module_owner(d)||module_reserved(d)))continue;
#endif
        Module *m;
        module_install_locked(0,r->file+NX64_HEADER,n-DRIVER_HEADER-NX64_HEADER,entry,NULL,d,usb,&m);
        if(m)m->install=i+1;
    }
    if(r)pages_put((uintptr_t)r);
    modules.locked=0;
}
static const char *driver_install(const uint8_t *file,unsigned n,unsigned entry){
    if(!driver_image(file,n,&entry))return "Invalid driver image.";
    if(!installed_drivers.ready)return "Install requires a mounted NativeOS data volume. Use driver load for Live.";
    if(power_pending||modules.locked)return "Driver service busy.";
    unsigned i=0;
    while(i<MAX_DEVICES&&installed_drivers.present[i])i++;
    if(i==MAX_DEVICES)return "Driver storage full.";
    InstalledDriver *r=(void *)(uintptr_t)pages_get(DRIVER_PAGES,0);
    if(!r)return "Insufficient memory.";
    modules.locked=1;
    Module *m;
    const char *why=module_install_locked(0,file+NX64_HEADER,n-NX64_HEADER,entry,NULL,NULL,0,&m);
    if(!m&&!why)why="No free matching device.";
    if(m){
        Device *d=m->device;
        uint64_t key=d?d->key:(uint64_t)m->image.match<<32;
#ifndef NATIVE_USB_MODULES
        if(d&&module_reserved(d))why="Device reserved by a built-in driver.";
#endif
        for(unsigned j=0;j<MAX_DEVICES;j++)if(installed_drivers.key[j]==key)
            why="A driver is already installed for this device. Uninstall it first.";
        if(!why){
            r->key=d?d->key:0;r->id=d?d->id:m->image.match;r->class_rev=d?d->class_rev:USB_SNAPSHOT;
            cp(r->file,file,n);
            unsigned total=DRIVER_HEADER+n;
            boot_image_sha256((uint8_t *)&r->key,total-32,r->digest);
            if(!ws_driver_write(i+1,(const uint8_t *)r,total))why="Driver save failed. Installation cancelled.";
        }
        if(why){
            if(!module_retire(m))why="Interrupt release pending. Retry unload.";
        }else{
            m->install=i+1;
            installed_drivers.present[i]=1;installed_drivers.key[i]=key;
        }
    }
    modules.locked=0;pages_put((uintptr_t)r);
    return why?why:module_describe(m);
}
static const char *driver_uninstall(unsigned id){
    if(power_pending||modules.locked)return "Driver service busy.";
    if(!installed_drivers.ready||!id||id>MAX_DEVICES||!installed_drivers.present[id-1])return "Unknown installation ID.";
    modules.locked=1;
    int ok=ws_driver_write(id,NULL,0);
    if(ok){
        installed_drivers.present[id-1]=0;installed_drivers.key[id-1]=0;
        for(unsigned i=0;i<MAX_DEVICES;i++){
            Module *m=modules.slot[i];
            if(m&&m->install==id){
                m->install=0;
                if(!module_retire(m)){modules.locked=0;return "Removed from disk. Retry driver unload.";}
                break;
            }
        }
    }
    modules.locked=0;
    return ok?"Driver uninstalled.":"Could not remove installed driver.";
}
static void driver_list(void){
    module_list();
    for(unsigned i=0;i<MAX_DEVICES;i++)if(installed_drivers.present[i]){
        char line[64];
        char *p=number(append_text(line,"Install "),i+1);
        unsigned j=0;
        while(j<MAX_DEVICES&&(!modules.slot[j]||modules.slot[j]->install!=i+1))j++;
        if(j<MAX_DEVICES)continue;
        append_text(p,"   Inactive");
        terminal_line(line);
    }
}
