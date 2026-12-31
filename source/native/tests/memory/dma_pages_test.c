#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static uint64_t next,freed;
static int writable;
static uint64_t pages_get(unsigned n,int low){assert(n&&low);return next;}
static void pages_put(uint64_t base){assert(!freed);freed=base;}
static int cache_dma(const void *p,uint64_t bytes,int strict){
    assert((uintptr_t)p==next&&bytes);
    return writable>strict;
}
static uint64_t pages_aligned(unsigned n,int low,unsigned align){assert(align&&!(align&(align-1)));return pages_get(n,low);}
#include "core/memory/dma_pages.h"
static int allow(uint16_t id,uint64_t a,uint64_t end){
    return id==8&&a==next&&end==next+4096;
}
int main(void){
    writable=1;
    assert(!dma_pages(0x80000800,1)&&!freed);
    next=0xfffff000;
    assert((uintptr_t)dma_pages(0x80000800,1)==next&&!freed);
    assert(!dma_pages(0x80000800,2)&&freed==next);
    freed=0;next=UINT64_C(1)<<32;
    assert(!dma_pages(0x80000800,1)&&freed==next);
    freed=0;next=0x201001;
    assert(!dma_pages(0x80000800,1)&&freed==next);
    freed=0;next=0x201000;writable=0;
    assert(!dma_pages(0x80000800,16)&&freed==next);
    writable=1;freed=0;dma_guard.allows=allow;
    assert(!dma_pages(0x80000900,1)&&freed==next&&dma_guard.denied==1);
    freed=0;assert((uintptr_t)dma_pages(0x80000800,1)==next&&!freed);
    assert(!dma_alloc32(0x80000800,1,1)&&freed==next);
    writable=2;freed=0;
    assert((uintptr_t)dma_alloc32(0x80000800,1,1)==next&&!freed);
    assert(!dma_span32((void *)(uintptr_t)next,0));
    assert(!dma_span32((void *)(uintptr_t)next,UINT64_MAX));
    assert(dma_buffer32(0x80000800,(void *)(uintptr_t)next,4096));
    assert(!dma_buffer32(0x80000900,(void *)(uintptr_t)next,4096));
    dma_guard.allows=NULL;
    next=0xfffffff0;
    assert(dma_buffer32(0,(void *)(uintptr_t)next,16));
    assert(!dma_buffer32(0,(void *)(uintptr_t)next,17));
    writable=0;assert(!dma_buffer32(0,(void *)(uintptr_t)next,1));
    puts("PASS DMA32 boundaries, alignment, rejected cache type and unpublished page release");
}
