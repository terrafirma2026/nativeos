#ifdef __x86_64__
#include "paging.h"
#else
static int mb_map_range(uint64_t base,uint64_t bytes){
    return mb_range(base,bytes);
}
#endif
// No EFI PCI I/O handles on this path. Size only assigned memory BARs
// for controllers used by Native. Preserve the BARs and command register.
static void mb_bars(Device *d){
    unsigned cls=d->class_rev>>8,key=d->key;
    int boot_disk=info.disk&&key==mb32(info.disk+56)&&(cls==0x010601||cls==0x010802);
    int video=0;
#ifdef __x86_64__
    video=cls==0x030000&&d->id==0x10501af4;
#endif
    if(!video&&!boot_disk&&cls!=0x0c0330&&cls!=0x020000&&cls!=0x028000&&cls!=0x040300)return;
    UINT16 cmd=pci_read(key,4);
    pci_write16(key,4,cmd&~7u);
    if(!(pci_read(key,4)&7)){
        for(unsigned i=0;i<6;i++){
            unsigned off=16+4*i,raw=d->bar[i];
            int wide=(raw&7)==4;
            if(wide&&i==5)break;
            UINT64 base=pci_base(d,i);
            if(base>=0x100000&&base<info.limit&&!(raw&3)){
                pci_write32(key,off,~0u);
                if(wide)pci_write32(key,off+4,~0u);
                UINT64 mask=pci_read(key,off)&~15u;
                mask|=(UINT64)(wide?pci_read(key,off+4):~0u)<<32;
                if(wide)pci_write32(key,off+4,d->bar[i+1]);
                pci_write32(key,off,raw);
                UINT64 size=~mask+1;
                if(size&&!(size&(size-1))&&!(base&(size-1))&&mb_map_range(base,size)){
                    d->length[i]=size;d->assigned=1;
                }
            }
            if(wide)i++;
        }
    }
    pci_write16(key,4,cmd);
}
