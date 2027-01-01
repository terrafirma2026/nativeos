// Physical pages owned by the boot CPU. A platform may register a dedicated
// DMA range after its CPU ranges. Otherwise DMA32 shares normal RAM.
#ifndef LAB_PAGES_H
#define LAB_PAGES_H
#include <stdint.h>
#include "../dma.h"
typedef struct {uint64_t first,end;} Extent;
enum { EXTENTS=256 };
static Extent ranges[EXTENTS],live[EXTENTS];
static unsigned used_ranges,dma_first;
static uint64_t managed,available,skipped,boot_pages;
static inline uint64_t ram_in_use(void){return boot_pages+(managed-available);}
static int pages_add(uint64_t base,uint64_t n){
    if(dma_first||(base&4095)||!n||n>(UINT64_MAX-base)/4096)return 0;
    uint64_t first=base>>12,end=first+n;
    if(first<256)first=256;
    if(first>=end||end>(UINT64_C(1)<<35))return 0;
    for(unsigned i=0;i<used_ranges;i++)
        if(ranges[i].first<end&&first<ranges[i].end)return 0;
    if(used_ranges==EXTENTS){skipped+=end-first;return 0;}
    ranges[used_ranges++]=(Extent){first,end};
    managed+=end-first;available+=end-first;
    return 1;
}
static inline int pages_add_dma(uint64_t base,uint64_t n){
    if(!used_ranges||!pages_add(base,n))return 0;
    dma_first=used_ranges-1;
    return 1;
}
static __attribute__((noinline)) uint64_t pages_aligned(unsigned count,int dma32,unsigned align){
    if(!align||(align&(align-1)))return 0;
    if(!count||count>available)return 0;
    unsigned slot=0;
    while(slot<EXTENTS&&live[slot].end)slot++;
    if(slot==EXTENTS)return 0;
    unsigned first=dma32?dma_first:0,last=!dma32&&dma_first?dma_first:used_ranges;
    for(unsigned pass=0;pass<(dma32?1u:2u);pass++){
        for(unsigned i=first;i<last;i++){
            uint64_t start=ranges[i].first,end=ranges[i].end;
            if(dma32&&end>0x100000)end=0x100000;
            if(!dma32&&!pass&&start<0x100000)start=0x100000;
            uint64_t mask=align-1;
            start=(start+mask)&~mask;
            while(start+count<=end){
                uint64_t next=start;
                for(unsigned j=0;j<EXTENTS;j++)
                    if(live[j].end>next&&live[j].first<start+count)next=live[j].end;
                if(next==start){
                    live[slot]=(Extent){start,start+count};
                    available-=count;return start<<12;
                }
                start=(next+mask)&~mask;
            }
        }
    }
    return 0;
}
static uint64_t pages_get(unsigned count,int dma32){
    return pages_aligned(count,dma32,1);
}
static int pages_put(uint64_t base){
    if(!base||(base&4095))return 0;
    for(unsigned i=0;i<EXTENTS;i++)if(live[i].first==base>>12){
        // Also catches a scratch page inside a larger driver allocation.
        if(dma_guard.retire&&!dma_guard.retire(i))return 0;
        available+=live[i].end-live[i].first;
        live[i]=(Extent){0};return 1;
    }
    return 0;
}
#endif
