// Installed drivers run synchronously at ring 0 on the foreground CPU.
// Every callback returns before the host reads its mailbox reply.
#include "image.h"
#include "transport.h"
#include "usb.h"
static Module *module_get(unsigned slot){
    return slot&&slot<=MAX_DEVICES?modules.slot[slot-1]:NULL;
}
static char module_message[77];
static const char *module_describe(Module *m){
    char *p=number(append_text(module_message,"Slot "),m->index+1);
    p=append_text(append_text(p,"   "),m->image.name);
    p=number(append_text(p,"   #"),m->image.generation);
    if(m->install)p=number(append_text(p,"   Install "),m->install);
#ifndef NATIVE_USB_MODULES
    if(m->draining){append_text(p,"   Draining");return module_message;}
#endif
    if(m->image.profile==ND_USB&&!m->usb.bound)append_text(p,"   Waiting");
    else if(!m->install)append_text(p,"   Ready");
    return module_message;
}
static void module_list(void){
    if(!modules.count){terminal_line("No local drivers loaded.");return;}
    for(unsigned i=0;i<MAX_DEVICES;i++){
        Module *m=modules.slot[i];
        if(!m)continue;
        terminal_line(module_describe(m));
        if(*m->image.status)terminal_line(m->image.status);
    }
}
// The PCI backend alone manages function ownership and replacement.
#ifndef NATIVE_USB_MODULES
#include "irq.h"
static Module *module_owner(const Device *d){
    return module_get(modules.owner[d-devices]);
}
static int module_inventory(unsigned index,PciInfo *p){
    if(!modules.count||index>=device_count)return 0;
    Module *m=module_owner(devices+index);
    if(!m)return 0;
    p->driver=m->image.name;
    p->generation=m->image.generation;
    p->irq=m->irq;
    p->status=m->draining?DEVICE_DRAINING:DEVICE_READY;
    p->reason=m->image.status;
    return 1;
}
static Device *module_pick(const ModuleImage *image){
    Device *choice=NULL;
    const NativePciMatch *f=&image->filter;
    int grouped=(f->mask&0xff0000)==0xff0000;
    Device *d=grouped?pci_first(f->cls>>16):devices;
    for(;d&&d<devices+device_count;d=grouped?pci_next(d):d+1){
        if(modules.owner[d-devices]||!module_matches(image,d))continue;
        if(!choice||d->key<choice->key)choice=d;
    }
    return choice;
}
static int module_pci_detach(Module *m,int replacing){
    int irq=m->image.request.modes!=0;
    int direct=irq||m->image.profile==ND_EDU;
    if(m->draining!=MODULE_ROUTE_PENDING&&(!direct||pci_endpoint(m->device))){
        const char *why=module_call(&m->image,ND_DETACH,m->device,0);
        if(irq&&why){m->draining=MODULE_DETACH_PENDING;return 0;}
    }
    if(replacing)return 1;
    if(irq&&!module_irq_stop(m)){m->draining=MODULE_ROUTE_PENDING;return 0;}
    if(direct)module_restore_command(m,m->device);
    modules.owner[m->device-devices]=0;
    return 1;
}
static const char *module_pci_attach(Module *m,ModuleImage *image,Device *d,int replacing){
    int irq=image->request.modes!=0;
    if(replacing&&(irq||m->image.request.modes))return "Unload the interrupt driver before replacement.";
    int direct=!replacing&&(irq||image->profile==ND_EDU);
    if(direct&&!module_decode(m,d,irq))return "PCI device unavailable.";
    if(irq&&!mapped(d,0,4)){
        module_restore_command(m,d);
        return "PCI BAR0 unavailable.";
    }
    uint32_t input=0;
    const char *error=module_sample(image,m,ND_ATTACH,&input);
    if(!error&&power_pending)error="Power action pending.";
    if(error){
        if(direct)module_restore_command(m,d);
        return error;
    }
    if(replacing){
        module_pci_detach(m,1);
        nx_release(&m->image.space);
    }
    modules.owner[d-devices]=m->index+1;
    return NULL;
}
#endif
static int module_retire(Module *m){
    if(m->image.profile==ND_USB)usb_class_unregister(&m->usb);
#ifndef NATIVE_USB_MODULES
    else if(!module_pci_detach(m,0)){
        desk.dirty=1;
        return 0;
    }
#endif
    nx_release(&m->image.space);
    modules.slot[m->index]=NULL;
    modules.count--;
    pages_put((uintptr_t)m);
    desk.dirty=1;
    return 1;
}
#ifndef NATIVE_USB_MODULES
// One coalesced notification per foreground turn, rotating across peers.
static void module_irq_dispatch(void){
    static unsigned cursor;
    unsigned ready=module_pending;
    if(!ready||modules.locked||power_pending)return;
    unsigned tail=ready&(~0u<<cursor);
    unsigned i=__builtin_ctz(tail?tail:ready);
    cursor=i+1;
    module_clear(i);
    Module *m=module_channels[i].owner;
    if(!m||m->draining||!m->irq)return;
    modules.locked=1;
    if(module_call(&m->image,ND_IRQ,m->device,1u<<(m->irq-1)))module_retire(m);
    modules.locked=0;
}
#endif
static const char *module_attach(ModuleImage *candidate,unsigned slot,Device *target,Module **bound){
    *bound=NULL;
    Module *m=module_get(slot);
    if(slot&&!m)return "Unknown driver slot.";
    if(m&&m->install)return "Uninstall the saved driver before replacement.";
    if(m&&m->image.profile!=candidate->profile)return "Incompatible replacement.";
    if(modules.generation==UINT32_MAX)return "Driver generation exhausted.";
    if(power_pending)return "Power action pending.";
    int usb=candidate->profile==ND_USB;
    Device *d=NULL;
    if(usb){
        if(m||target)return "Unload the previous USB driver first.";
    }
#ifndef NATIVE_USB_MODULES
    else{
        d=m?m->device:target?target:module_pick(candidate);
        if(!d||((target||m)&&!module_matches(candidate,d))||(!m&&module_owner(d)))return NULL;
    }
#endif
    candidate->generation=++modules.generation;
    if(!m){
        unsigned i=0;
        while(i<MAX_DEVICES&&modules.slot[i])i++;
        if(i==MAX_DEVICES)return "All driver slots are in use.";
        m=(Module *)(uintptr_t)pages_get(1,0);
        if(!m)return "No driver control page.";
        *m=(Module){.device=d,.index=i};
    }
    const char *why=NULL;
    if(usb){
        m->usb=(UsbClass){.id=candidate->match,.context=m,.event=module_usb_event,.name=m->image.name};
        if(!usb_class_register(&m->usb))why="USB driver already registered.";
    }
#ifndef NATIVE_USB_MODULES
    else why=module_pci_attach(m,candidate,d,slot!=0);
#endif
    if(why){
        if(!slot)pages_put((uintptr_t)m);
        return why;
    }
    m->image=*candidate;
    *candidate=(ModuleImage){0};
    if(!slot){modules.slot[m->index]=m;modules.count++;}
    desk.dirty=1;
#ifndef NATIVE_USB_MODULES
    if(m->image.request.modes){
        why=module_irq_start(m);
        if(why)return module_retire(m)?why:"Interrupt release pending. Retry unload.";
    }
#endif
    *bound=m;
    return NULL;
}
// Console installs, replacements and temporary diagnostic drivers share
// the same prepare, match, attach and release transaction under the lock.
typedef struct {
    const char *label,*source;
    unsigned profile,cls,mask;
} ModuleReader;
static const char *module_install_locked(unsigned slot,const uint8_t *code,unsigned length,unsigned entry,
                                         const ModuleReader *reader,Device *target,unsigned usb_id,Module **bound){
    ModuleImage image={0};
    *bound=NULL;
    const char *why=module_prepare(&image,code,length,entry);
    if(!why&&usb_id&&(image.profile!=ND_USB||image.match!=usb_id))why="USB device selection changed.";
    if(!why&&reader&&(image.profile!=reader->profile||image.match||
       image.filter.cls!=reader->cls||image.filter.mask!=reader->mask||
       image.filter.first||image.filter.last!=255))why="Unexpected driver selection.";
    if(!why)why=module_attach(&image,slot,target,bound);
    nx_release(&image.space);
    return why;
}
static const char *module_load(unsigned slot,const uint8_t *code,unsigned length,unsigned entry){
    if(power_pending||modules.locked)return "Driver service busy.";
    modules.locked=1;
    Module *bound;
    const char *why=module_install_locked(slot,code,length,entry,NULL,NULL,0,&bound);
    modules.locked=0;
    if(why)return why;
    return bound?module_describe(bound):"No free matching device.";
}
static const char *module_run(unsigned slot){
    Module *m=module_get(slot);
    if(!m)return "Unknown driver slot.";
    if(power_pending||modules.locked)return "Driver is busy.";
#ifndef NATIVE_USB_MODULES
    if(m->draining)return "Interrupt release pending. Retry unload.";
#endif
    modules.locked=1;
#ifdef NATIVE_USB_MODULES
    const char *why=module_usb_call(m,ND_REQUEST);
#else
    uint32_t input=0;
    int usb=m->image.profile==ND_USB;
    const char *why=usb?module_usb_call(m,ND_REQUEST):module_sample(&m->image,m,ND_REQUEST,&input);
    if(why){if(!usb)module_retire(m);}
#endif
    if(!why&&*m->image.status)terminal_line(m->image.status);
    modules.locked=0;
    desk.dirty=1;
    return why?why:module_describe(m);
}
static const char *module_unload(unsigned slot){
    Module *m=module_get(slot);
    if(!m)return "Unknown driver slot.";
    if(modules.locked)return "Driver service busy.";
    modules.locked=1;
    int ok=module_retire(m);
    modules.locked=0;
    return ok?"Driver unloaded.":"Interrupt release pending. Retry unload.";
}
// Block power handoff while any device still owns a route.
static int module_shutdown(void){
    if(modules.locked)return 0;
    modules.locked=1;
    for(unsigned i=0;i<MAX_DEVICES;i++)if(modules.slot[i])module_retire(modules.slot[i]);
    modules.locked=0;
    return !modules.count;
}
