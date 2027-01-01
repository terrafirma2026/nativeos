#include "target.h"
// PCI and I/O APIC configuration are serialized on the BSP. A physical
// line has one destination. Multiple devices may share it on that CPU.
enum { PIN_LOW=0xa000|VECTOR_INTX, PIN_MASK=1u<<16 };
static IntxSource *pin_peer(IntxSource *head,volatile UINT32 *io,unsigned index,UINT32 key){
    for(IntxSource *p=head;p;p=p->next)
        if(p->io==io&&p->index==index&&(!key||p->key==key))return p;
    return NULL;
}
static int intx_release(IntxSource *s){
    volatile UINT32 *io=s->io;
    if(!io)return 1;
    if(pci_read(s->key,0)==s->id){
        pci_write16(s->key,4,pci_read(s->key,4)|0x400);
        if(!(pci_read(s->key,4)&0x400))return 0;
    }
    // A remote CPU may still be acknowledging this member. Keep its
    // storage pinned on a busy result. Never wait inside the IRQ engine.
    UINT32 active=1;
    if(!__atomic_compare_exchange_n(&s->active,&active,0,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)&&active)return 0;
    for(IntxSource *p=*s->owner;p;p=p->next)
        if(p!=s&&p->io==io&&p->index==s->index){s->io=NULL;return 1;}
    if(!pin_write(io,s->index,PIN_LOW|PIN_MASK)||
       !pin_write(io,s->index+1,s->high)||!pin_write(io,s->index,s->low))return 0;
    s->io=NULL;
    return 1;
}
static __attribute__((cold)) int intx_claim(const Device *d,IntxSource *s,unsigned core,
    volatile UINT64 *events,volatile UINT32 *status,volatile UINT32 *mask){
    if(!d||!s||(!events&&(!s->pending||!s->bit||core))||!status||!mask||
       s->io||!mp_table||dma_guard.allows||
       hardware.pci_incomplete||pci_read(d->key,0)!=d->id)return 0;
    UINT32 cmd=pci_read(d->key,4);
    if((cmd&0x402)!=0x402)return 0;
    if(cmd&(1u<<20)){
        PciCaps caps=pci_caps(d->key);
        if(!caps.complete||caps.msi!=d->msi||caps.msix!=d->msix)return 0;
        if((caps.msi||caps.msix)&&!device_irq_available(d,NULL))return 0;
    }else if(d->msi||d->msix)return 0;
    unsigned id=irq_target(core);
    if(id>=255)return 0;
    IntxSource **owner=core?(IntxSource **)(speed_pages[core-1]+AP_INTX_HEAD/4):&intx_bsp;
    if(s->owner&&s->owner!=owner)return 0;
    unsigned pin=(pci_read(d->key,60)>>8)&255,input=0;
    UINT32 base=pin_target(mp_table,d->key,pin,&input);
    if(!base||(base&4095)||input>119||span_type(mapping_types,base,4096)!=MT_UC)return 0;
    volatile UINT32 *io=(void *)(UINTN)base;
    unsigned index=16+input*2;
    if(pin_peer(*owner,io,index,d->key))return 0;
    // A live unmanaged peer could hold the line asserted forever.
    for(unsigned i=0;i<device_count;i++){
        UINT32 other=devices[i].key;
        if(other==d->key||pci_read(other,0)==~0u||(pci_read(other,4)&0x400))continue;
        unsigned line=0,other_pin=(pci_read(other,60)>>8)&255;
        if(pin_target(mp_table,other,other_pin,&line)==base&&line==input&&
           !pin_peer(*owner,io,index,other))return 0;
    }
    IntxSource *peer=pin_peer(*owner,io,index,0);
    if(peer){
        s->low=peer->low;s->high=peer->high;
    }else{
        UINT32 version=pin_read(io,1);
        if(version==~0u||input>((version>>16)&255))return 0;
        s->low=pin_read(io,index);s->high=pin_read(io,index+1);
        if((s->low&0x15000)!=PIN_MASK||(s->high&0x10000))return 0;
        if(!pin_write(io,index+1,id<<24)||!pin_write(io,index,PIN_LOW)){
            pin_write(io,index,PIN_LOW|PIN_MASK);
            pin_write(io,index+1,s->high);pin_write(io,index,s->low);
            return 0;
        }
    }
    s->key=d->key;s->id=d->id;s->index=index;s->io=io;
    s->events=events;s->status=status;s->mask=mask;
    if(!s->owner){
        s->owner=owner;s->next=*owner;
        __atomic_store_n(owner,s,__ATOMIC_RELEASE);
    }
    return IRQ_INTX;
}
static int intx_enable(IntxSource *s){
    if(!s->io||pci_read(s->key,0)!=s->id)return 0;
    __atomic_store_n(&s->active,1,__ATOMIC_RELEASE);
    pci_write16(s->key,4,pci_read(s->key,4)&~0x400u);
    return !(pci_read(s->key,4)&0x400);
}
