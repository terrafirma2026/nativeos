// Use the production page allocator and firmware-format walker. Only the
// remapping registers are synthetic. A flush completion can be withheld.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "core/memory/pages.h"
enum { MAX_DEVICES=8, MT_WB=1, mapping_types=0 };
static _Alignas(4096) uint8_t ram[8<<20];
static _Alignas(4096) uint64_t entries[512],root[512];
static const volatile uint64_t *iommu_page(uint64_t a){return (void *)(uintptr_t)a;}
#include "core/memory/iommu.h"
static unsigned span_type(int unused,uint64_t p,uint64_t n){
    (void)unused;
    // Synthetic, WB data range above 4 GiB. Only page tables need backing.
    if(p>=0x100000000ULL&&p+n<=0x200000000ULL)return MT_WB;
    return p>=(uintptr_t)ram&&p+n<=(uintptr_t)ram+sizeof ram?MT_WB:0;
}
#define zero(p,n) memset(p,0,n)
static uint8_t (*ring)[4096];
static struct {uint8_t (*dma)[4096];} nv;
#include "core/memory/domain.h"
static unsigned fail,invalidations,missing;
static unsigned domain_index(uint16_t rid){return rid?rid-1u:MAX_DEVICES;}
static int domain_present(const DmaDomain *d){return d->rid!=missing;}
static int domain_sync(DmaDomain *d,int context){
    (void)d;(void)context;invalidations++;return !fail;
}
static int domain_attach(DmaDomain *d){
    d->root=dma_table(1);
    if(!d->root)return 0;
    d->slot=entries+d->rid*(domains->amd?4:2);
    d->slot[0]=(uintptr_t)d->root|(domains->amd?AMD_RW|(4<<9)|3:1);
    d->slot[1]=domains->amd?d->rid:(domains->levels-2)|(d->rid<<8);
    return 1;
}
static DmaMap map;
static DmaUnit unit;
static void setup(unsigned amd,unsigned levels,uint64_t cap){
    memset(entries,0,sizeof entries);memset(live,0,sizeof live);
    used_ranges=managed=available=0;fail=0;
    assert(pages_add((uintptr_t)ram,sizeof ram/4096));
    map=(DmaMap){.amd=amd,.levels=levels,.max_leaf=amd?3:intel_leaf_level(cap)};domains=&map;
    root[0]=(uintptr_t)entries|1;
    unit=(DmaUnit){.amd=amd,.root=(uintptr_t)(amd?entries:root),.cap=cap};
    dma_units=&unit;dma_count=1;
    missing=dma_guard.lost=dma_guard.failed=dma_guard.mapped=0;
    dma_guard.allows=domain_admit;dma_guard.retire=domain_retire;
}
static void check(unsigned amd){
    setup(amd,4,1024);
    uint64_t before=available,a=pages_get(515,1),b=pages_get(1,1),c=pages_get(3,1);
    assert(a&&b&&c);
    assert(!domain_admit(0,a,a+4096)&&!domain_admit(MAX_DEVICES+1,a,a+4096));
    assert(domain_admit(MAX_DEVICES,b,b+4096));
    assert(map.devices[MAX_DEVICES-1].rid==MAX_DEVICES&&!map.devices[0].root);
    assert(pages_put(b));
    b=pages_get(1,1);
    assert(b==a+515*4096);
    assert(!domain_admit(1,a,a+1)&&!domain_admit(1,a,b+4096));
    assert(domain_admit(1,a,b)&&domain_admit(1,b,b+4096));
    assert(!domain_admit(2,a,b)&&domain_admit(2,c+4096,c+8192));
    assert(dma_guard.mapped==517);
    unsigned done=invalidations;
    assert(domain_admit(1,a,b)&&invalidations==done);
    assert(dma_inherited(1,a,b+4096)&&!dma_inherited(1,a,b+4097));
    assert(!dma_inherited(2,a,b)&&!dma_inherited(1,c+4096,c+8192));
    assert(dma_inherited(2,c+4096,c+8192)&&!dma_inherited(2,c,c+4096));
    assert(pages_put(a)&&!dma_inherited(1,a,b)&&dma_inherited(1,b,b+4096));
    assert(pages_put(b)&&pages_put(c)&&available==before);
    assert(!dma_guard.mapped&&!dma_inherited(2,c+4096,c+8192));
    // Exhaust table space midway through a new mapping. No leaf is live.
    a=pages_get(1,1);
    uint64_t hold=pages_get(available-2,1);
    assert(hold&&available==2&&!domain_admit(2,a,a+4096)&&available==2);
    assert(pages_put(hold)&&domain_admit(2,a,a+4096));
    fail=1;before=available;
    assert(!pages_put(a)&&dma_guard.failed&&available==before);
    assert(pages_get(1,1)!=a&&!domain_admit(1,a,a+4096));
}
// Read the resulting tables through the independent firmware walker. Keep
// another grant alive so retirement has to unmap, then check final teardown.
static void sizes(unsigned amd,unsigned levels,unsigned sizes,unsigned offset,unsigned pages,
                  unsigned small,unsigned medium,unsigned large){
    setup(amd,levels,(256ULL<<(levels-2))|(uint64_t)sizes<<34);
    assert(pages_add(0x100000000ULL,1<<20));
    uint64_t before=available,anchor=pages_get(1,1),base=pages_get(offset+pages+1,0);
    uint64_t a=base+4096ULL*offset,end=a+4096ULL*pages;
    assert(base==0x100000000ULL&&domain_admit(1,anchor,anchor+4096));
    assert(domain_admit(1,a,end)&&dma_guard.mapped==pages+1);
    assert(!dma_inherited(1,a-4096,a)&&!dma_inherited(1,end,end+4096));
    unsigned count[3]={0};
    for(uint64_t pos=a;pos<end;){
        uint64_t next=dma_leaf(&unit,(uintptr_t)map.devices[0].root,levels,pos);
        assert(next>pos&&next<=end);
        unsigned kind=next-pos==4096?0:next-pos==(1<<21)?1:2;
        assert(next-pos==(4096ULL<<(9*kind)));
        count[kind]++;pos=next;
    }
    assert(count[0]==small&&count[1]==medium&&count[2]==large);
    assert(pages_put(base)&&dma_guard.mapped==1);
    assert(!dma_inherited(1,a,a+1)&&!dma_inherited(1,end-1,end));
    assert(dma_inherited(1,anchor,anchor+4096));
    assert(pages_put(anchor)&&available==before);
}
static void removal(unsigned amd,int on_release){
    setup(amd,4,1024);
    uint64_t a=pages_get(1,1),b=pages_get(1,1),c=pages_get(1,1),other=pages_get(1,1);
    assert(domain_admit(1,a,a+4096)&&domain_admit(1,b,b+4096)&&domain_admit(2,other,other+4096));
    missing=1;
    assert(!(on_release?pages_put(a):domain_admit(1,a,a+4096)));
    assert(!map.devices[0].root&&!dma_guard.failed&&dma_guard.lost==1&&dma_guard.mapped==1);
    missing=0;
    assert(!domain_admit(1,c,c+4096)&&!domain_admit(1,b,b+4096));
    assert(!pages_put(a)&&!pages_put(b)&&pages_put(c));
    assert(dma_inherited(2,other,other+4096)&&pages_put(other)&&!dma_guard.mapped);
}
int main(void){
    enum { M=512,G=M*M };
    assert(intel_leaf_level(2ULL<<34)==1&&intel_leaf_level(7ULL<<34)==1);
    sizes(0,3,0,0,6*M,6*M,0,0);
    sizes(0,3,1,0,G,0,M,0);
    sizes(0,3,3,0,G,0,0,1);
    for(unsigned amd=0;amd<=1;amd++){
        removal(amd,0);removal(amd,1);
        sizes(amd,4,3,0,515,3,1,0);
        sizes(amd,4,3,511,515,3,1,0);
        sizes(amd,4,3,1,M,M,0,0);
        sizes(amd,4,3,1,2*G+M,512,512,1);
        sizes(amd,4,3,0,3*G,0,0,3);
    }
    check(0);check(1);
    puts("PASS VT-d and AMD-Vi 4 KiB/2 MiB/1 GiB grants, mixed edges, reuse, removal and timeout quarantine");
}
