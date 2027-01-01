// Native publishes physical buffer addresses. Verify that the inherited
// domain maps the complete range read/write to the very same physical pages.
// Never modify a firmware table or disable translation. Boot CPU only.
#ifndef NATIVE_IOMMU_H
#define NATIVE_IOMMU_H
#include "../dma.h"
#define IO_ADDRESS UINT64_C(0x000ffffffffff000)
#define AMD_RW (UINT64_C(3)<<61)
typedef struct {
    uint64_t root,cap,ext;
    unsigned amd;
} DmaUnit;
static DmaUnit *dma_units;
static unsigned dma_count;

// Intel VT-d legacy second-stage entries and AMD-Vi host page tables.
// Only ordinary consecutive levels and 4 KiB, 2 MiB or 1 GiB leaves.
// Return the first address beyond this leaf or zero on any uncertainty.
static uint64_t dma_leaf(const DmaUnit *u,uint64_t table,unsigned levels,uint64_t a){
    if(levels<1||levels>5||a>>(12+9*levels))return 0;
    for(unsigned level=levels;level;level--){
        const volatile uint64_t *p=iommu_page(table);
        if(!p)return 0;
        unsigned shift=12+9*(level-1);
        uint64_t e=p[(a>>shift)&511];
        table=e&IO_ADDRESS;
        if(u->amd){
            if((e&(AMD_RW|1))!=(AMD_RW|1))return 0;
            unsigned next=(e>>9)&7;
            if(next){
                if(next!=level-1)return 0;
                continue;
            }
        }else{
            if((e&3)!=3)return 0;
            if(level>1&&!(e&128))continue;
            if(level>1&&!(u->cap&(UINT64_C(1)<<(32+level))))return 0;
        }
        uint64_t size=UINT64_C(1)<<shift;
        if(level>3||table!=(a&~(size-1)))return 0;
        return table+size;
    }
    return 0;
}
static int dma_identity(const DmaUnit *u,uint16_t rid,uint64_t a,uint64_t end){
    const volatile uint64_t *p;
    uint64_t entry;
    unsigned levels;
    if(u->amd){
        // IVRS requester aliases and segmented device tables are unsupported.
        if((rid>>7)>(u->root&511))return 0;
        p=iommu_page((u->root&IO_ADDRESS)+((uint64_t)(rid>>7)<<12));
        if(!p)return 0;
        p+=4*(rid&127);
        entry=p[0];
        if((entry&3)!=3||(entry&AMD_RW)!=AMD_RW||
           (entry&(UINT64_C(1)<<55))||(p[2]&1))return 0;
        levels=(entry>>9)&7;
        if(!levels)return 1; // Valid untranslated domain with both permissions.
    }else{
        p=iommu_page(u->root&IO_ADDRESS);
        if(!p)return 0;
        uint64_t root=p[2*(rid>>8)];
        if(!(root&1)||(root&~(IO_ADDRESS|1)))return 0;
        p=iommu_page(root&IO_ADDRESS);
        if(!p)return 0;
        p+=2*(rid&255);
        entry=p[0];
        unsigned type=(entry>>2)&3,aw=p[1]&7;
        if(!(entry&1)||(entry&0xff0)||aw<1||aw>3||
           !(u->cap&(256u<<aw)))return 0;
        if(type==2)return !!(u->ext&64); // Hardware pass-through context.
        if(type==3||(type==1&&!(u->ext&4)))return 0;
        levels=aw+2;
    }
    do{
        a=dma_leaf(u,entry&IO_ADDRESS,levels,a);
        if(!a)return 0;
    }while(a<end);
    return 1;
}
static int dma_inherited(uint16_t rid,uint64_t start,uint64_t end){
    // Conservative intersection for multi-unit systems. Never pick the first
    // unit that happens to permit a range belonging to another controller.
    for(unsigned i=0;i<dma_count;i++)
        if(!dma_identity(dma_units+i,rid,start,end))return 0;
    return dma_count!=0;
}
#endif
