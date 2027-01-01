static volatile UINT8 *device_mapping(Device *d,unsigned bar_index,UINT64 bytes,int enable){
    UINT64 a=pci_base(d,bar_index);
    if(a<0x100000||a>=0x7fff00000000ULL||!d->assigned||bytes>d->length[bar_index]||
       pci_read(d->key,0)!=d->id||
       !cache_mmio(a,d->length[bar_index]))return NULL;
    UINT16 cmd=pci_read(d->key,4);
    if(!(cmd&2)){
        // Drivers may enable register decode on their own assigned BARs.
        // Passive inventory never changes PCI command bits.
        if(!enable||!device_dma_ready())return NULL;
        pci_write16(d->key,4,cmd|2);
        if(!(pci_read(d->key,4)&2))return NULL;
    }
    return (volatile UINT8 *)(UINTN)a;
}
static volatile UINT8 *mapped(Device *d,unsigned bar_index,UINT64 bytes){
    return device_mapping(d,bar_index,bytes,0);
}
static inline UINT32 mm32(volatile UINT8 *p,unsigned off){return *(volatile UINT32 *)(p+off);}
