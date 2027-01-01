// The driver declares a PCI match. The host chooses the matching function
// and validates mailbox replies. ND_PCI, ND_PCH and ND_SATA return read-only
// observations. ND_EDU and explicit IRQ owners also receive BAR0.
#ifndef NATIVE_MODULE_PCI_H
#define NATIVE_MODULE_PCI_H
#include "../../core/dma.h"
#include "../../platform/endpoint.h"
static int module_pch(Device *d){
    return (d->id==0xa2b18086||d->id==0xa1318086)&&(d->class_rev>>8)==0x118000&&
           d->assigned&&d->length[0]>=12&&pci_base(d,0)>=0x100000;
}
static int module_sata(Device *d){
    return (d->class_rev>>8)==0x010601&&d->assigned&&d->length[5]>=16&&pci_base(d,5)>=0x100000;
}
static int module_pci_free(Device *d){
    return !module_reserved(d);
}
static int module_edu(Device *d){
    return d&&d->id==0x11e81234u&&d->class_rev==0x00ff0010u&&d->assigned&&
           d->bar[0]>=0x100000&&!(d->bar[0]&0xfffff)&&d->length[0]==0x100000;
}
// Message interrupts are PCI writes. Admit one scratch page through the
// existing DMA engine before the driver can enable its message source.
static int module_dma(ModuleImage *image,Device *d,NativePciInfo *info){
    uint64_t dma=(uintptr_t)image->space.scratch;
    if(!device_dma_ready()||!dma_access(d->key,image->space.scratch,4096))return 0;
    info->dma_lo=(uint32_t)dma;info->dma_hi=dma>>32;
    return 1;
}
static int module_snapshot(ModuleImage *image,Module *m,uint32_t *value){
    Device *d=m->device;
    unsigned key=d->key;
    if(pci_read(key,0)!=d->id||pci_read(key,8)!=d->class_rev)return 0;
    unsigned header=(pci_read(key,12)>>16)&127,command=pci_read(key,4);
    if(header>1||command==UINT32_MAX)return 0;
    NativePciInfo snapshot={.command=command&65535u,.status=command>>16,
        .flags=(d->msi?ND_PCI_MSI:0)|(d->msix?ND_PCI_MSIX:0)};
    if(image->request.modes){
        if(header||!pci_endpoint(d))return 0;
        uint64_t base=pci_base(d,0);
        snapshot.address=key;
        snapshot.bar_lo=(uint32_t)base;snapshot.bar_hi=base>>32;
        snapshot.bar_len=d->length[0];
        if(image->request.modes&(ND_IRQ_MSI|ND_IRQ_MSIX)){
            if(!module_dma(image,d,&snapshot))return 0;
            snapshot.command=pci_read(key,4)&65535u;
        }
    }
    // Offset 0x2c has a different meaning on a bridge.
    if(!header){
        snapshot.subsystem=pci_read(key,0x2c);
        snapshot.flags|=ND_PCI_SUBSYSTEM;
    }
    if(pci_read(key,0)!=d->id)return 0;
    module_pci_mail(image)->info=snapshot;
    *value=0;
    return 1;
}
static int module_sensor(ModuleImage *image,Module *m,uint32_t *value){
    Device *d=m->device;
    unsigned bar=image->profile==ND_PCH?0:5;
    if(pci_read(d->key,8)!=d->class_rev||pci_read(d->key,16+4*bar)!=d->bar[bar]||
       ((d->bar[bar]&6)==4&&(bar==5||pci_read(d->key,20+4*bar)!=d->bar[bar+1])))return 0;
    volatile UINT8 *p=mapped(d,bar,bar?16:12);
    if(!p)return 0;
    if(!bar){
        if(!(p[8]&1))return 0;
        *value=(*(volatile UINT16 *)p)&511;
    }else{
        if(!(mm32(p,4)&0x80000000u))return 0;
        *value=mm32(p,12);
    }
    return 1;
}
static int module_edu_sample(ModuleImage *image,Module *m,uint32_t *value){
    Device *d=m->device;
    if(!module_edu(d)||!pci_endpoint(d))return 0;
    unsigned key=d->key;
    uint64_t bar=pci_base(d,0);
    NativePciInfo info={.address=key,.bar_lo=(uint32_t)bar,.bar_hi=bar>>32,
                        .bar_len=(uint32_t)d->length[0]};
    if(!module_dma(image,d,&info))return 0;
    uint32_t cmd=pci_read(key,4);
    info.command=cmd&65535u;info.status=cmd>>16;
    module_pci_mail(image)->info=info;
    *value=0;
    return 1;
}
static const struct {
    int (*accept)(Device *);
    int (*sample)(ModuleImage *,Module *,uint32_t *);
} module_profiles[]={
    [ND_EDU]={module_edu,module_edu_sample},
    [ND_PCH]={module_pch,module_sensor},
    [ND_SATA]={module_sata,module_sensor},
    [ND_PCI]={module_pci_free,module_snapshot}
};
static int module_matches(const ModuleImage *image,Device *d){
    if(image->profile==ND_USB)return 0;
    unsigned rev=d->class_rev&255;
    const NativePciMatch *f=&image->filter;
    return (d->id&65535u)&&(d->id&65535u)!=65535u&&
           (!image->match||image->match==d->id)&&((d->class_rev>>8)&f->mask)==f->cls&&
           rev>=f->first&&rev<=f->last&&module_profiles[image->profile].accept(d);
}
// Recheck the live device before each observation, including replacements.
static const char *module_sample(ModuleImage *image,Module *m,unsigned event,uint32_t *value){
    if(!module_matches(image,m->device)||!module_profiles[image->profile].sample(image,m,value))
        return "Device reading unavailable.";
    return module_call(image,event,m->device,*value);
}
// IRQ owners prepare BAR0 with PCI pin delivery disabled. A passive
// reader never changes the command register.
static int module_decode(Module *m,Device *d,int irq){
    if(!pci_endpoint(d))return 0;
    if(irq&&(!clock_ready||module_reserved(d)||!device_irq_available(d,NULL)||
       d->length[0]<4||d->length[0]>UINT32_MAX||!pci_base(d,0)))return 0;
    unsigned key=d->key;
    uint32_t cmd=pci_read(key,4);
    if(cmd==UINT32_MAX)return 0;
    m->command=cmd&65535u;
    uint32_t bits=irq?0x402u:2u,want=m->command|bits;
    if(m->command!=want){
        pci_write16(key,4,(uint16_t)want);
        if((pci_read(key,4)&bits)!=bits){pci_write16(key,4,(uint16_t)(cmd&65535u));return 0;}
    }
    return 1;
}
static void module_restore_command(Module *m,Device *d){
    if(pci_endpoint(d))pci_write16(d->key,4,(uint16_t)m->command);
}
#endif
