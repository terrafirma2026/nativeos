// One domain per PCI requester. IOVA equals the buffer address, so a
// driver can use the same descriptors on direct and translated machines.
// Large leaves cover only complete, aligned spans inside one allocation.
#ifndef NATIVE_DMA_DOMAIN_H
#define NATIVE_DMA_DOMAIN_H
typedef struct { uint64_t *root; volatile uint64_t *slot; uint16_t rid,id; unsigned users; } DmaDomain;
typedef struct { uint64_t base; uint32_t count,domain; } DmaGrant;
typedef struct {
    DmaDomain devices[MAX_DEVICES];
    DmaGrant grants[EXTENTS+2]; // allocator slots plus boot storage and Ethernet
    unsigned levels,amd,busy,flush,max_leaf;
} DmaMap;
static DmaMap *domains;

// Non-coherent VT-d units require table writes to reach memory before
// invalidation. The CPU cache line size is verified at admission.
static inline void domain_clean(const void *base,unsigned bytes){
    if(!domains||!domains->flush)return;
    uintptr_t start=(uintptr_t)base,line=domains->flush;
    for(uintptr_t p=start&~(line-1);p<start+bytes;p+=line)
        __asm__ volatile("clflush (%0)"::"r"(p):"memory");
}
static uint64_t *dma_table(unsigned pages){
    uint64_t p=pages_get(pages,1);
    if(!p)return NULL;
    if(span_type(mapping_types,p,(uint64_t)pages*4096)!=MT_WB){
        pages_put(p);return NULL;
    }
    zero((void *)(uintptr_t)p,pages*4096);
    domain_clean((void *)(uintptr_t)p,pages*4096);
    return (uint64_t *)(uintptr_t)p;
}
// VT-d CAP.SLLPS, bits 35:34. Use 4 KiB for unknown encodings.
// AMD-Vi host PTEs use Next Level zero at the terminating level.
static inline unsigned intel_leaf_level(uint64_t cap){
    unsigned sizes=(cap>>34)&15;
    return sizes==3?3:sizes==1?2:1;
}
static int domain_leaf(uint64_t entry){
    return domains->amd?!(entry&(7u<<9)):!!(entry&128);
}
typedef struct {
    volatile uint64_t *entry;
    unsigned pages,shift; // length in 4 KiB pages, log2(pages per entry)
} DmaRun;

// Descend through existing directories even when the request could use a
// larger leaf. A live subtree is never replaced or mistaken for a buffer.
static DmaRun domain_run(DmaDomain *d,uint64_t a,unsigned left,int prepare){
    uint64_t *table=d->root;
    for(unsigned level=domains->levels;level;level--){
        unsigned shift=9*(level-1),index=(a>>(12+shift))&511;
        uint64_t *entry=table+index;
        if(level>1){
            if(*entry&&!domain_leaf(*entry)){
                table=(uint64_t *)(uintptr_t)(*entry&IO_ADDRESS);
                continue;
            }
            if(prepare&&!*entry&&(level>domains->max_leaf||!(left>>shift)||
               (a&((4096ULL<<shift)-1)))){
                uint64_t *child=dma_table(1);
                if(!child)break;
                dma_release();
                *entry=(uintptr_t)child|(domains->amd?AMD_RW|1|((level-1)<<9):3);
                domain_clean(entry,1);
                table=child;
                continue;
            }
        }
        if(!shift&&left==1){
            if(prepare?*entry!=0:(!(*entry&1)||(*entry&IO_ADDRESS)!=a))break;
            return (DmaRun){entry,1,0};
        }
        if(level>3||(a&((4096ULL<<shift)-1)))break;
        unsigned n=left>>shift;
        if(n>512-index)n=512-index;
        unsigned j=0;
        for(;j<n;j++){
            uint64_t e=entry[j];
            if(prepare){if(e)break;}
            else if(!(e&1)||(level>1&&!domain_leaf(e))||
                    (e&IO_ADDRESS)!=a+((uint64_t)j<<(12+shift)))break;
        }
        if(!j)break;
        return (DmaRun){entry,j<<shift,shift};
    }
    return (DmaRun){0};
}
// The hardware backend owns context publication and cache invalidation.
static int domain_attach(DmaDomain *d);
static int domain_sync(DmaDomain *d,int context);
// Keep short plans on the caller's stack. Longer ranges can re-walk the
// prepared suffix without allocating scratch memory or limiting grant size.
enum { SAVED_RUNS=4 };
static inline __attribute__((always_inline)) int grant_change(const DmaGrant *g,const DmaRun *plan){
    DmaDomain *d=domains->devices+g->domain;
    uint64_t a=g->base;
    unsigned left=g->count;
    for(unsigned i=0;left;i++){
        DmaRun run=plan&&i<SAVED_RUNS?plan[i]:domain_run(d,a,left,plan!=NULL);
        if(!run.pages){dma_guard.failed=1;return 0;}
        uint64_t flags=domains->amd?(AMD_RW|1):(3|(run.shift?128:0));
        unsigned n=run.pages>>run.shift;
        for(unsigned j=0;j<n;j++)
            run.entry[j]=plan?(a+((uint64_t)j<<(12+run.shift)))|flags:0;
        domain_clean((const void *)run.entry,n*sizeof *run.entry);
        a+=4096ULL*run.pages;left-=run.pages;
    }
    if(domain_sync(d,0))return 1;
    // Unknown translation-cache state. Retain every outstanding grant
    // and its backing allocation until hardware reset.
    dma_guard.failed=1;
    return 0;
}
// Context invalidation must complete before reclaiming page directories.
static void domain_free(uint64_t *table,unsigned levels){
    if(levels>1)for(unsigned i=0;i<512;i++)
        if((table[i]&1)&&!domain_leaf(table[i]))domain_free((void *)(uintptr_t)(table[i]&IO_ADDRESS),levels-1);
    pages_put((uintptr_t)table);
}
static int domain_close(DmaDomain *d){
    d->slot[0]=domains->amd?1:0;
    if(!domain_sync(d,1)){dma_guard.failed=1;return 0;}
    domain_free(d->root,domains->levels);
    d->root=NULL;
    return 1;
}
// The immutable PCI slot is also the DMA domain slot. Device removal
// never frees the slot for a replacement during the current boot.
static unsigned domain_index(uint16_t rid);
static int domain_present(const DmaDomain *d);
// On observed removal, revoke the whole context. There is no proof of
// device drain, so keep its grant records and buffer allocations pinned.
// A closed root with outstanding users stays quarantined until reboot.
static int domain_current(DmaDomain *d){
    if(!d->root)return 0;
    if(domain_present(d))return 1;
    dma_guard.lost++;
    if(domain_close(d)){
        for(unsigned i=0;i<EXTENTS+2;i++){
            DmaGrant *g=domains->grants+i;
            if(g->count&&domains->devices+g->domain==d)dma_guard.mapped-=g->count;
        }
    }
    return 0;
}
static int domain_retire(unsigned slot){
    DmaGrant *g=domains->grants+slot;
    if(!g->count)return 1;
    if(dma_guard.failed||domains->busy)return 0;
    domains->busy=1;
    DmaDomain *d=domains->devices+g->domain;
    int ok=domain_current(d)&&(d->users==1?domain_close(d):grant_change(g,NULL));
    if(ok){d->users--;dma_guard.mapped-=g->count;g->count=0;}
    domains->busy=0;
    return ok;
}
static int domain_install(uint16_t rid,uint64_t start,uint64_t end){
    if(!start||end<=start||((start|end)&4095)||end>(1ULL<<(12+9*domains->levels)))return 0;
    unsigned slot=0;
    while(slot<EXTENTS&&(start>>12<live[slot].first||end>>12>live[slot].end))slot++;
    if(slot==EXTENTS){
        if(start==(uintptr_t)ring&&end-start==sizeof(*ring))slot++;
        else if(start!=(uintptr_t)nv.dma||end-start!=sizeof(*nv.dma))return 0;
    }
    DmaGrant *g=domains->grants+slot;
    unsigned n=(end-start)>>12;
    if(g->count){
        DmaDomain *owner=domains->devices+g->domain;
        return owner->rid==rid&&domain_current(owner)&&g->base==start&&g->count==n;
    }
    if(span_type(mapping_types,start,end-start)!=MT_WB)return 0;
    unsigned k=domain_index(rid);
    if(k>=MAX_DEVICES)return 0;
    DmaDomain *d=domains->devices+k;
    if(d->users&&!domain_current(d))return 0;
    if(!d->root){
        d->rid=rid;
        if(!domain_attach(d))return 0;
    }
    // Prepare every intermediate page before publishing the first leaf.
    DmaRun plan[SAVED_RUNS];
    uint64_t a=start;
    for(unsigned i=0;a<end;i++){
        DmaRun run=domain_run(d,a,(end-a)>>12,1);
        if(!run.pages){
            if(!d->users)domain_close(d);
            return 0;
        }
        if(i<SAVED_RUNS)plan[i]=run;
        a+=4096ULL*run.pages;
    }
    *g=(DmaGrant){start,n,k};
    d->users++;
    if(!grant_change(g,plan))return 0;
    dma_guard.mapped+=n;
    return 1;
}
static int domain_admit(uint16_t rid,uint64_t a,uint64_t end){
    if(dma_guard.failed||domains->busy)return 0;
    domains->busy=1;
    int ok=domain_install(rid,a,end);
    domains->busy=0;
    return ok;
}
#endif
