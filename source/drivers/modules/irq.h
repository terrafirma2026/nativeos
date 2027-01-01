// Each channel owns one BSP message vector. Pin records stay at stable
// addresses because the shared INTx chain outlives any one driver image.
enum { MODULE_DETACH_PENDING=1, MODULE_ROUTE_PENDING };
_Static_assert(ND_IRQ_MSI==(1u<<(IRQ_MSI-1))&&ND_IRQ_MSIX==(1u<<(IRQ_MSIX-1))&&
               ND_IRQ_INTX==(1u<<(IRQ_INTX-1)), "PCI interrupt mode bits");
static struct {
    Module *owner;
    IntxSource pin;
} module_channels[MODULE_VECTORS];

static inline void module_clear(unsigned i){
    // Only the BSP changes the bitmap. A single memory instruction cannot
    // lose a different channel if an interrupt arrives during dispatch.
    __asm__ volatile("btrl %1,%0":"+m"(module_pending):"r"(i):"cc","memory");
}
static const char *module_irq_start(Module *m){
    NativeIrq q=m->image.request;
    Device *d=m->device;
    unsigned i=0;
    while(i<MODULE_VECTORS&&module_channels[i].owner)i++;
    if(i==MODULE_VECTORS)return "No free driver interrupt vector.";
    IntxSource *pin=NULL;
    volatile UINT32 *status=NULL,*mask=NULL;
    if(q.modes&ND_IRQ_INTX){
        if(q.status>d->length[0]-4||q.mask>d->length[0]-4)return "Invalid interrupt register.";
        volatile UINT8 *bar=mapped(d,0,d->length[0]);
        if(!bar)return "Interrupt registers unavailable.";
        status=(volatile UINT32 *)(bar+q.status);
        mask=(volatile UINT32 *)(bar+q.mask);
        pin=&module_channels[i].pin;
        pin->pending=&module_pending;pin->bit=1u<<i;
    }
    m->channel=i;
    module_channels[i].owner=m;
    module_clear(i);
    if(!irq_route(d,VECTOR_MODULE+i,q.slots,q.modes&ND_IRQ_MSI,&m->irq,pin,NULL,status,mask))
        return "No compatible PCI interrupt route.";
    // Attaching a translation domain disables bus mastering. Re-enable
    // only after DMA admission, device preparation and message routing.
    if(m->irq!=IRQ_INTX){
        unsigned cmd=pci_read(d->key,4);
        if(!(cmd&4))pci_write16(d->key,4,cmd|4);
        if((pci_read(d->key,4)&6)!=6||!pci_endpoint(d))return "PCI messages disabled.";
    }
    return module_call(&m->image,ND_IRQ_READY,d,1u<<(m->irq-1));
}
static int module_irq_stop(Module *m){
    unsigned i=m->channel;
    if(module_channels[i].owner!=m)return 1;
    if(!irq_stop(m->device,&m->irq,&module_channels[i].pin))return 0;
    module_channels[i].owner=NULL;
    module_clear(i);
    return 1;
}
