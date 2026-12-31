#ifdef NATIVE_MULTIBOOT
#include "multiboot/storage.h"
#endif
static void boot_ram(const EFI_MEMORY_DESCRIPTOR *map,UINTN bytes,UINTN stride){
    if(stride<sizeof *map||bytes%stride)return;
#ifdef NATIVE_MULTIBOOT
    // Only low memory is identity mapped at entry. Admit it before allocating page tables.
    for(unsigned high=0;high<2;high++)
#endif
    for(UINTN off=0;off<bytes;off+=stride){
        const EFI_MEMORY_DESCRIPTOR *m=(const void *)((const UINT8 *)map+off);
        if(m->Type!=EfiConventionalMemory||!(m->Attribute&EFI_MEMORY_WB)||
           (m->Attribute&EFI_MEMORY_RUNTIME)||(m->PhysicalStart&4095)||
           m->NumberOfPages>((UINT64_MAX-m->PhysicalStart)>>12))continue;
#ifdef NATIVE_MULTIBOOT
        if((m->PhysicalStart>=1ULL<<32)!=high)continue;
        if(high&&!mb_map_range(m->PhysicalStart,m->NumberOfPages*4096))mb_fail("Cannot map high RAM");
#endif
        cache_add_ram(m->PhysicalStart,m->NumberOfPages);
    }
}
static __attribute__((noreturn)) void native_start(EFI_MEMORY_DESCRIPTOR *map,UINTN bytes,UINTN ds){
    cache_init();
    boot_ram(map,bytes,ds);
#ifdef NATIVE_MULTIBOOT
    if(!mb_map_range((uintptr_t)screen.pixels,frame_bytes()))mb_fail("Cannot map framebuffer");
#endif
    iommu_start(map,bytes,ds);
    pci_discover();
#ifdef NATIVE_MULTIBOOT
    mb_storage();
#endif
    display_cache_start();
    ram_large_start();
    identity_root=identity_active();
    run();
}
