// Valhall CSF address spaces use AArch64 stage-1 descriptors. Build
// offline in the DMA pool. Never edit a table while the GPU can walk it.
#include "core/dma.h"
typedef struct {
    uint64_t *root;
    unsigned bits,capacity,used;
} MaliVm;
static unsigned mali_levels(unsigned bits){return (bits-12+8)/9;}
static int mali_vm_init(MaliVm *v,void *tables,unsigned pages,unsigned bits){
    if(bits<32||bits>48||pages<mali_levels(bits)||!dma_span32(tables,(uint64_t)pages<<12))return 0;
    *v=(MaliVm){tables,bits,pages,1};
    memset(tables,0,4096);
    return 1;
}
// Descriptor 0 selects non-cacheable memory. The MCU needs executable
// pages for its program, ordinary GPU data always stays non-executable.
static int mali_vm_page(MaliVm *v,uint64_t va,void *page,int write,int exec){
    uintptr_t first=(uintptr_t)v->root,pa=(uintptr_t)page;
    if(!v->root||(va&4095)||(va>>v->bits)||!dma_span32(page,4096)||
       (pa>=first&&(pa-first)/4096<v->capacity))return 0;
    uint64_t *table=v->root;
    for(unsigned i=mali_levels(v->bits)-1;i;i--){
        uint64_t *entry=&table[(va>>(12+9*i))&511];
        if(!*entry){
            if(i>v->capacity-v->used)return 0;
            table=v->root+512*v->used++;
            memset(table,0,4096);
            *entry=(uintptr_t)table|3;
        }else{
            uintptr_t next=*entry&~4095ull;
            if((*entry&4095)!=3||next<=first||(next-first)/4096>=v->used)return 0;
            table=(void *)next;
        }
    }
    uint64_t *pte=&table[(va>>12)&511];
    if(*pte)return 0;
    *pte=pa|(exec?0:3ull<<53)|(write?0:128)|0xe43; // nG, AF, outer shareable, user page
    return 1;
}
static int mali_vm_data(MaliVm *v,uint64_t va,void *page){
    return mali_vm_page(v,va,page,1,0);
}
static uint64_t mali_pair(uintptr_t p){
    uint32_t lo=read32(p);
    return lo|((uint64_t)read32(p+4)<<32);
}
static void mali_write_pair(uintptr_t p,uint64_t value){
    write32(p,(uint32_t)value);
    write32(p+4,value>>32);
}
// AS0 belongs to the command-stream controller. UPDATE has a separate IRQ.
static int mali_as_update(uintptr_t as,const MaliVm *vm){
    uint64_t tt=vm?(uintptr_t)vm->root:0;
    unsigned attr=vm?0x4c:0;
    unsigned cfg=vm?((1u<<24)|((55-vm->bits)<<6)|6):1; // NC table walks, 4K or unmapped
    if(read32(as+0x28)&1)return 0;
    dma_release();
    mali_write_pair(as,tt);
    mali_write_pair(as+8,attr);
    mali_write_pair(as+0x30,cfg);
    if(mali_pair(as)!=tt||mali_pair(as+8)!=attr||mali_pair(as+0x30)!=cfg)return 0;
    write32(as+0x18,1);
    return 1;
}
