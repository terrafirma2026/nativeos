#pragma once
// Extend the identity map on the BSP before worker startup. Bootstrap
// tables cover 4 GiB. Only allocate extra tables for populated regions.
extern uint64_t tables[];
static uint64_t *mb_child(uint64_t *entry){
    if(!*entry){
        // boot_ram admits each extent only after it is identity mapped.
        uint64_t page=pages_get(1,0);
        if(!page)return NULL;
        zero((UINT8 *)(UINTN)page,4096);
        *entry=page|3;
    }
    return (void *)(UINTN)(*entry&~4095ULL);
}
static int mb_map_range(uint64_t base,uint64_t bytes){
    if(!mb_range(base,bytes))return 0;
    uint64_t end=base+bytes;
    if(end<=1ULL<<32)return 1;
    if(base<1ULL<<32)base=1ULL<<32;
    for(uint64_t p=base&~0x1fffffULL;p<end;p+=0x200000){
        uint64_t *pdpt=mb_child(tables+(p>>39));
        if(!pdpt)return 0;
        uint64_t *pd=mb_child(pdpt+((p>>30)&511));
        if(!pd)return 0;
        pd[(p>>21)&511]=p|0x83;
    }
    return 1;
}
