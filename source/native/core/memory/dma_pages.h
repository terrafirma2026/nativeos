// The boot CPU allocates the persistent pages. An AP receives only its
// validated region. Install or check mappings at admission, never on the IRQ path.
#ifndef NATIVE_DMA_PAGES_H
#define NATIVE_DMA_PAGES_H
#include "dma_region.h"
static void *dma_alloc_aligned32(uint32_t key,unsigned count,int strict,unsigned align){
    uint64_t base=align==1?pages_get(count,1):pages_aligned(count,1,align);
    if(!base)return NULL;
    void *p=(void *)(uintptr_t)base;
    uint64_t bytes=(uint64_t)count<<12;
    if(dma_admit32(key,p,bytes,strict))return p;
    // Never published to a device. No drain or quiesce needed.
    pages_put(base);
    return NULL;
}
static void *dma_alloc32(uint32_t key,unsigned count,int strict){
    return dma_alloc_aligned32(key,count,strict,1);
}
static void *dma_pages(uint32_t key,unsigned count){
    return dma_alloc32(key,count,0);
}
#endif
