#pragma once
#include "../filesystem/disk.h"
// One motherboard table walk, before the final memory map. Consumers
// read the snapshot rather than walking the XSDT from each driver.
static unsigned has_wdat;
static const UINT8 *boot_fadt,*boot_iommu;
static int boot_acpi;
static int acpi_valid(const UINT8 *b,UINT32 n){
    if(!b||n<20||n>1024*1024)return 0;
    UINT8 sum=0;
    for(UINT32 i=0;i<n;i++)sum+=b[i];
    return sum==0;
}
static const UINT8 *boot_madt;
static void acpi_root(const UINT8 *root){
    if(!root||!same_bytes(root,(const UINT8*)"RSD PTR ",8)||!acpi_valid(root,20))return;
    unsigned wide=root[15]>=2;
    if(wide&&(u32le(root+20)!=36||!acpi_valid(root,36)))return;
    if(wide&&!u64le(root+24))wide=0;
    UINT64 addr=wide?u64le(root+24):u32le(root+16);
#ifdef NATIVE_MULTIBOOT
    // Both ABIs start with only the low 4 GiB addressable.
    if(addr>0xfff00000u)return;
#endif
    const UINT8 *x=(const UINT8*)(UINTN)addr;
    if(!x||!same_bytes(x,(const UINT8*)(wide?"XSDT":"RSDT"),4))return;
    UINT32 n=u32le(x+4),stride=wide?8:4;
    if(n<36+stride||(n-36)%stride||!acpi_valid(x,n))return;
    if(boot_acpi){boot_acpi=-1;return;}
    boot_acpi=1;
    for(UINT32 k=36;k<n;k+=stride){
        addr=wide?u64le(x+k):u32le(x+k);
#ifdef NATIVE_MULTIBOOT
        if(addr>0xfff00000u){boot_acpi=-1;return;}
#endif
        const UINT8 *f=(const UINT8*)(UINTN)addr;
        if(f&&same_bytes(f,(const UINT8*)"APIC",4)&&acpi_valid(f,u32le(f+4)))boot_madt=f;
        if(f&&(same_bytes(f,(const UINT8*)"DMAR",4)||same_bytes(f,(const UINT8*)"IVRS",4))){
            if(boot_iommu)boot_acpi=-1;
            boot_iommu=f;
        }
        if(f&&same_bytes(f,(const UINT8*)"WDAT",4)&&acpi_valid(f,u32le(f+4)))has_wdat=1;
        if(!f||!same_bytes(f,(const UINT8*)"FACP",4))continue;
        UINT32 len=u32le(f+4);
        if(len<116||!acpi_valid(f,len))continue;
        boot_fadt=f;
    }
}
