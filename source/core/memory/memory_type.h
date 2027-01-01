// Intel SDM vol. 3A, Memory Cache Control. Resolve effective types for
// Native's identity-mapped regions above 1 MiB. No PAT or MTRR writes.
#ifndef LAB_MEMORY_TYPE_H
#define LAB_MEMORY_TYPE_H
#include <stdint.h>
enum { MT_UC=0,MT_WC=1,MT_WT=4,MT_WP=5,MT_WB=6,MT_UCM=7,MT_UNKNOWN=8,MT_MIXED };
enum { CACHE_REGIONS=32 };
typedef struct { uint64_t start,end; unsigned type; } MemoryRegion;
typedef struct {
    uint64_t root,mask,pat;
    unsigned count,def;
    MemoryRegion region[CACHE_REGIONS];
} MemoryTypes;

static unsigned effective_type(unsigned m,unsigned p){
    if(m==MT_UNKNOWN||p==2||p==3||p>7)return MT_UNKNOWN;
    if(p==MT_UC)return MT_UC;
    if(p==MT_WC)return MT_WC;
    if(p==MT_WB)return m;
    if(m==MT_UC)return MT_UC;
    if(m==MT_WC)return p==MT_UCM?MT_WC:MT_UC;
    if(p==MT_UCM)return m==MT_WP?MT_WC:MT_UC;
    return p;
}
static int type_valid(unsigned t){
    return t==MT_UC||t==MT_WC||t==MT_WT||t==MT_WP||t==MT_WB;
}
static int region_add(MemoryTypes *m,uint64_t base,uint64_t mask){
    if(!(mask&0x800))return 1;
    uint64_t a=base&m->mask,size=(~mask&m->mask)+4096;
    if(!type_valid(base&255)||m->count>=CACHE_REGIONS||
       (size&(size-1))||(a&(size-1)))return 0;
    m->region[m->count++]=(MemoryRegion){a,a+size,base&255};
    return 1;
}
// Stop at every MTRR boundary even when a huge page spans it.
static unsigned range_type(const MemoryTypes *m,uint64_t a,uint64_t *end){
    unsigned seen=0;
    for(unsigned i=0;i<m->count;i++){
        const MemoryRegion *r=&m->region[i];
        if(a>=r->end)continue;
        if(a>=r->start)seen|=1u<<r->type;
        uint64_t next=a<r->start?r->start:r->end;
        if(next<*end)*end=next;
    }
    if(!seen)return m->def;
    if(seen&1)return MT_UC;
    if(seen==((1u<<MT_WB)|(1u<<MT_WT)))return MT_WT;
    return (seen&(seen-1))?MT_UNKNOWN:(unsigned)__builtin_ctz(seen);
}
// Read the existing four-level UEFI mapping. Require writable identity
// mappings at every target. PAT is bit 7 for 4 KiB and bit 12 for large pages.
static unsigned mapping_type(const MemoryTypes *m,uint64_t a,uint64_t *end){
#ifdef __i386__
    // Flat protected mode. Only the platform can supply an enabled MTRR snapshot.
    return m&&a<=UINT32_MAX&&*end<=0x100000000ULL?range_type(m,a,end):MT_UNKNOWN;
#else
    uint64_t table=m->root;
    if(!table||a<0x100000||a>=(1ULL<<47))return MT_UNKNOWN;
    for(int shift=39;shift>=12;shift-=9){
        const volatile uint64_t *entries=(const volatile uint64_t *)(uintptr_t)table;
        uint64_t e=entries[(a>>shift)&511];
        uint64_t low=(1ULL<<shift)-1,limit=(a|low)+1;
        if(limit<*end)*end=limit;
        if((e&3)!=3)return MT_UNKNOWN;
        table=e&m->mask;
        if(shift==12||(e&128)){
            if(shift==39||(table&~low)!=(a&~low))return MT_UNKNOWN;
            unsigned pat=((e>>3)&3)|((e>>(shift==12?7:12)&1)<<2);
            return effective_type(range_type(m,a,end),(m->pat>>(pat*8))&255);
        }
        if(!table||table>=(1ULL<<47))return MT_UNKNOWN;
    }
    return MT_UNKNOWN;
#endif
}
static unsigned span_type(const MemoryTypes *m,uint64_t a,uint64_t bytes){
    if(!bytes||a<0x100000||a>=(1ULL<<47)||bytes>(1ULL<<47)-a)return MT_UNKNOWN;
    uint64_t end=a+bytes,next=end;
    unsigned type=mapping_type(m,a,&next);
    while(next<end){
        a=next;next=end;
        unsigned t=mapping_type(m,a,&next);
        if(type!=t)return MT_MIXED;
    }
    return type;
}
#endif
