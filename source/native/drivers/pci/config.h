// Segment 0 configuration access. The key already selects bus, device and function.
#ifndef NATIVE_PCI_CONFIG_H
#define NATIVE_PCI_CONFIG_H
static inline void pci_select(UINT32 key,unsigned off){
    __asm__ volatile("outl %0,%w1"::"a"(key|(off&252)),"d"(0xcf8):"memory");
}
static UINT32 pci_read(UINT32 key,unsigned off){
    UINT32 data;
    pci_select(key,off);
    __asm__ volatile("inl %w1,%0":"=a"(data):"d"(0xcfc):"memory");
    return data;
}
static void pci_write16(UINT32 key,unsigned off,UINT16 val){
    pci_select(key,off);
    __asm__ volatile("outw %w0,%w1"::"a"(val),"d"(0xcfc+(off&2)):"memory");
}
static inline void pci_write32(UINT32 key,unsigned off,UINT32 val){
    pci_select(key,off);
    __asm__ volatile("outl %0,%w1"::"a"(val),"d"(0xcfc):"memory");
}
// Walk conventional capabilities once per inspection. Discovery uses the
// observed offsets only after a complete walk. Reject ambiguous routes.
typedef struct {UINT8 msi,msix,express,complete;} PciCaps;
static PciCaps pci_caps(UINT32 key){
    PciCaps c={0};
    unsigned at=pci_read(key,0x34)&255;
    for(unsigned i=0;i<48&&at;i++){
        if(at<64||at>252||(at&3))return c;
        UINT32 value=pci_read(key,at);
        switch(value&255){
        case 5:if(c.msi)return c;c.msi=at;break;
        case 16:if(!c.express)c.express=at;break;
        case 17:if(c.msix)return c;c.msix=at;break;
        }
        at=(value>>8)&255;
    }
    c.complete=!at;
    return c;
}
#endif
