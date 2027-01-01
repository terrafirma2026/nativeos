// Installed driver callbacks run as trusted ring-0 code. Each has its
// own allocation. The NRD1 mailbox is the loader protocol, not a
// sandbox. ND_EDU drivers receive their device BAR and own it directly.
#ifndef NATIVE_MODULE_IMAGE_H
#define NATIVE_MODULE_IMAGE_H
#include "policy.h"
#if defined(NATIVE_USB_MODULES)
#include "portable.h"
#elif !defined(NATIVE_MODULE_HOST_TEST)
#include "apps/x64/ring0.h"
#endif
typedef struct {
    NxSpace space;
    uint32_t entry,generation,profile,match;
    NativePciMatch filter;
#ifndef NATIVE_USB_MODULES
    NativeIrq request;
#endif
    char name[25],status[65];
} ModuleImage;

static NativeDriver *module_mail(ModuleImage *image){
    return (NativeDriver *)(image->space.data+NX_MAIL_OFFSET);
}
static NativePci *module_pci_mail(ModuleImage *image){
    return (NativePci *)(module_mail(image)+1);
}
static const char *module_call(ModuleImage *image,unsigned event,Device *d,uint32_t input){
    NativeDriver *m=module_mail(image);
    NativePci *pci=module_pci_mail(image);
    uint32_t id=d?d->id:image->profile==ND_USB?image->match:0,cls=d?d->class_rev:0;
    // Preserve only the eight state words in the mailbox across calls.
    __builtin_memset(m,0,offsetof(NativeDriver,state));
    __builtin_memset(m->name,0,sizeof m->name);
    __builtin_memset(m->status,0,sizeof m->status);
    pci->match=event==ND_IDENTIFY?(NativePciMatch){.last=255}:image->filter;
    if(!((image->profile==ND_PCI||image->profile==ND_EDU)&&
         (event==ND_ATTACH||event==ND_REQUEST)))pci->info=(NativePciInfo){0};
    m->event=event;m->input=input;m->id=id;m->class_rev=cls;m->generation=image->generation;
    int rc=nx_call(&image->space,image->entry);
    if(rc)return "Driver declined the event.";
    if(!module_valid(m,event,image->profile,id,cls,image->generation))return "Invalid driver reply.";
    if(event==ND_IDENTIFY){
#ifdef NATIVE_USB_MODULES
        if(m->profile!=ND_USB)return "Choose a USB driver for this platform.";
#else
        if(m->op==ND_IRQ_REQUEST){
            NativeIrq *q=(NativeIrq *)(pci+1);
            if((m->profile==ND_PCI&&!m->value)||!module_irq_valid(*q))return "Invalid PCI interrupt request.";
            image->request=*q;
        }
#endif
        if(!module_filter(m->profile,m->value,pci->match))return "Invalid device selection.";
        image->profile=m->profile;
        image->match=m->value;
        image->filter=pci->match;
        copy_text(image->name,sizeof image->name,m->name);
    }else if(!same_text(m->name,image->name))return "Driver name changed.";
    copy_text(image->status,sizeof image->status,m->status);
    return NULL;
}
static const char *module_prepare(ModuleImage *image,const uint8_t *code,unsigned bytes,unsigned entry){
    if(!code||!bytes||bytes>NX_MAX||entry>=bytes)return "Invalid driver image.";
    if(!nx_allocate(&image->space,code,bytes,entry,ND_USB_MAX/4096))return "No driver memory.";
    image->entry=entry;
    return module_call(image,ND_IDENTIFY,NULL,0);
}
#endif
