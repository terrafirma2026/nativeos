#pragma once
// Build once after firmware and direct enumeration have been reconciled.
// Zero terminates a chain. The links fit the padding in each PCI record.
_Static_assert(MAX_DEVICES<=255,"PCI class link width");
enum { PCI_STORAGE=1, PCI_NETWORK=2, PCI_DISPLAY=3, PCI_MEDIA=4, PCI_SERIAL_BUS=12 };
static UINT8 pci_heads[256];
static void pci_index(void){
    __builtin_memset(pci_heads,0,sizeof pci_heads);
    for(unsigned n=device_count;n;n--){
        Device *d=devices+n-1;
        UINT8 *head=pci_heads+(d->class_rev>>24);
        d->next_class=*head?*head-n:0;
        *head=n;
    }
}
static inline Device *pci_first(UINT8 group){
    unsigned n=pci_heads[group];
    return n?devices+n-1:NULL;
}
static Device *pci_class(unsigned type){
    for(Device *d=pci_first(type>>16);d;d=pci_next(d))
        if((d->class_rev>>8)==type)return d;
    return NULL;
}
