static Device *pci_network(void){
    if(!clock_ready||!cache_supported())return NULL;
    Device *best=NULL;
    for(Device *d=pci_first(PCI_NETWORK);d;d=pci_next(d)){
        UINT64 a=pci_base(d,2);
        if(!d->msi||!rtl_candidate(d->id,d->class_rev)||a<0x100000||
           a>=0xfffff000||(a&4095)||!d->assigned||(d->length[2]&&d->length[2]<256)||
           !cache_mmio(a,256)||!dma_region(ring,sizeof(*ring),0))continue;
        // Firmware may leave memory decode off during the handoff. Only
        // inspect XID with decode on. startnic repeats this before reset.
        UINT16 cmd=pci_read(d->key,4);
        if(!(cmd&2))pci_write16(d->key,4,cmd|2);
        int ok=(pci_read(d->key,4)&2)&&(((*(volatile UINT32 *)(UINTN)(a+0x40)>>20)&0x7cf)==RTL_XID);
        if(!(cmd&2))pci_write16(d->key,4,cmd);
        if(!ok)continue;
        if(!best||d->key<best->key)best=d;
    }
    return best;
}
