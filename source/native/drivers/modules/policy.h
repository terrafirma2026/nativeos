// NRD1 is the loader's value ABI. A callback identifies itself and reports
// results. The ND_PCI, ND_PCH and ND_SATA profiles also request checked
// host-mediated observations; ND_EDU owns its device BAR directly.
#ifndef NATIVE_MODULE_POLICY
#define NATIVE_MODULE_POLICY
#include <stdint.h>
#include <stddef.h>
#include "dev/tiny/include/driver.h"
#include "apps/x64/image.h"
_Static_assert(sizeof(unsigned)==4&&offsetof(NativeDriver,name)==72&&
               sizeof(NativeDriver)==164&&sizeof(NativeDriver)+sizeof(NativePci)+sizeof(NativeUsb)<=NX_MAIL_SIZE,
               "NRD1 mailbox layout");
static int module_valid(const NativeDriver *r,unsigned event,unsigned profile,
                        uint32_t id,uint32_t cls,unsigned generation){
    if(r->magic!=ND_MAGIC||r->abi!=ND_ABI||r->event!=event||r->id!=id||
       r->class_rev!=cls||r->generation!=generation||!r->name[0]||
       !nx_printable(r->name,sizeof r->name)||!nx_printable(r->status,sizeof r->status))return 0;
    if(!r->profile||r->profile>ND_USB)return 0;
    int pci=r->profile==ND_PCI||r->profile==ND_EDU;
    if(event==ND_IDENTIFY)return !profile&&(r->op==ND_IDLE||(pci&&r->op==ND_IRQ_REQUEST));
    if(!generation||r->profile!=profile||r->op!=ND_IDLE)return 0;
    return (pci&&(event==ND_IRQ_READY||event==ND_IRQ))||
           (profile==ND_USB&&event==ND_USB_DONE)||event==ND_ATTACH||event==ND_REQUEST||event==ND_DETACH;
}
static int module_irq_valid(NativeIrq q){
    if(!q.modes||(q.modes&~(ND_IRQ_MSI|ND_IRQ_MSIX|ND_IRQ_INTX)))return 0;
    if(q.slots>2048||!!q.slots!=!!(q.modes&ND_IRQ_MSIX))return 0;
    if(!(q.modes&ND_IRQ_INTX))return !q.status&&!q.mask;
    return q.status!=q.mask&&!((q.status|q.mask)&3);
}
// An optional constraint can only narrow a profile. Generic PCI readers
// must select an exact vendor/device pair or at least one class bit.
static int module_filter(unsigned profile,unsigned id,NativePciMatch f){
    if(id&&(!(id&0xffffu)||(id&0xffffu)==0xffffu))return 0;
    if(profile==ND_USB)return id&&!f.mask&&!f.cls&&!f.first&&f.last==255;
    return (profile!=ND_PCI||id||f.mask)&&f.mask<=0xffffffu&&!(f.cls&~f.mask)&&
           f.first<=f.last&&f.last<=255;
}
#endif
