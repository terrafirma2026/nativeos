#ifndef NATIVE_PCI_NAMES_H
#define NATIVE_PCI_NAMES_H
// Share the class codes while preserving the short SSH labels and long UI labels.
static const char *pci_class_name(unsigned cls,int compact){
    switch(cls>>8){
    case 0x0108:return compact?"NVMe":"NVMe controller";
    case 0x0106:return compact?"SATA":"SATA controller";
    case 0x0200:return "Ethernet";
    case 0x0280:return compact?"Network":"Network adapter";
    case 0x0300:return compact?"Display":"Display adapter";
    case 0x0403:return "HD Audio";
    case 0x0600:return compact?"Host":"Host bridge";
    case 0x0601:return compact?"LPC":"LPC bridge";
    case 0x0604:return "PCI bridge";
    case 0x0c03:
        if(cls==0x0c0330)return compact?"xHCI":"USB xHCI";
        return compact?"USB":"USB controller";
    case 0x0c05:return "SMBus";
    default:return compact?"Other":"PCI device";
    }
}
#endif
