// Take a read-only snapshot before building the allocator. Other platforms
// retain their firmware memory types until their rules can be verified.
#ifndef LAB_CACHE_H
#define LAB_CACHE_H
#include "mtrr.h"
#include "lines.h"
static MemoryTypes policy;
static unsigned frame_type=MT_UNKNOWN;
static uint64_t cache_excluded;
static uint64_t frame_bytes(void){return (uint64_t)screen.pitch*screen.height*4;}
static void cache_snapshot(MemoryTypes *m,CpuId cpu){
    if((cpu.d&0x11020)!=0x11020)return;
    unsigned bits=cpu_physical_bits();
    if(!bits)return;
    uint64_t cr0,cr3,cr4;
    __asm__ volatile("mov %%cr0,%0;mov %%cr3,%1;mov %%cr4,%2":"=r"(cr0),"=r"(cr3),"=r"(cr4));
    if((cr0&(3ULL<<29))||(cr4&(1u<<12)))return;
    if(!mtrr_snapshot(m,bits))return;
    m->pat=cpu_counter(0x277);
    if((cr3&m->mask)>=(1ULL<<47))return;
    m->root=cr3&m->mask;
}
// The allocator and PAT writer keep their existing platform restrictions.
// Other Intel CPUs can still inspect the inherited mappings for device I/O.
static MemoryTypes inherited_types;
static const MemoryTypes *mapping_types=&policy;
static void cache_init(void){
    CpuId cpu=cpu_leaf(1,0);
#ifndef NATIVE_VM_TEST
    CpuId vendor=cpu_leaf(0,0);
    if(!dell_skylake(vendor,cpu)){
        int intel=vendor.b==0x756e6547&&vendor.d==0x49656e69&&vendor.c==0x6c65746e;
        int amd=vendor.b==0x68747541&&vendor.d==0x69746e65&&vendor.c==0x444d4163;
        if(intel||amd||(cpu.c&(1u<<31))){
            cache_snapshot(&inherited_types,cpu);
            mapping_types=&inherited_types;
        }
        return;
    }
#else
    (void)inherited_types;
#endif
    cache_snapshot(&policy,cpu);
}
static int display_mapping(uint64_t address,uint64_t bytes,int registers){
    unsigned type=span_type(mapping_types,address,bytes);
    return type==MT_UC||(!registers&&type==MT_WC);
}
// EFI_MEMORY_WB advertises capability. Only admit verified WB subranges
// on supported hardware. Coalesce adjacent leaves into one allocator extent.
static void cache_add_ram(uint64_t a,uint64_t count){
    if(!policy.root){pages_add(a,count);return;}
    if((a&4095)||a>=(1ULL<<47)||count>((1ULL<<47)-a)/4096)return;
    uint64_t end=a+count*4096,first=0;
    if(a<0x100000)a=0x100000;
    while(a<end){
        uint64_t next=end;
        if(mapping_type(&policy,a,&next)==MT_WB){
            if(!first)first=a;
        }else{
            if(first)pages_add(first,(a-first)/4096);
            first=0;
            cache_excluded+=(next-a)/4096;
        }
        a=next;
    }
    if(first)pages_add(first,(end-first)/4096);
}
static int cache_mmio(uint64_t address,uint64_t length){
    return !policy.root||span_type(&policy,address,length)==MT_UC;
}
static int cache_dma(const void *p,uint64_t length,int strict){
    return (!strict&&!policy.root)||span_type(mapping_types,(uintptr_t)p,length)==MT_WB;
}
static const char *type_name(unsigned type){
    switch(type){
        case MT_WB:return "WB";
        case MT_WC:return "WC";
        case MT_UC:return "UC";
        case MT_WT:return "WT";
        case MT_WP:return "WP";
        case MT_MIXED:return "mixed";
        default:return "unverified";
    }
}
#endif
