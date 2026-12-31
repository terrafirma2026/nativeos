#ifndef NATIVE_DMA_REGION_H
#define NATIVE_DMA_REGION_H
#include "../dma.h"
static inline int dma_region(const void *p,uint64_t bytes,int strict){
    return dma_span32(p,bytes)&&cache_dma(p,bytes,strict);
}
// A class driver may lend a subspan of a page. Enforce the controller's
// address width and the same cache and requester policy as allocated pages.
static inline int dma_buffer32(uint32_t key,const void *p,uint64_t bytes){
    return dma_range32(p,bytes)&&cache_dma(p,bytes,0)&&dma_access(key,p,bytes);
}
static inline int dma_admit32(uint32_t key,const void *p,uint64_t bytes,int strict){
    return dma_region(p,bytes,strict)&&dma_access(key,p,bytes);
}
#endif
