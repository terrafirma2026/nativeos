// Boot CPU only, after WB admission and before workers start. Merge only
// complete, aligned runs inside one admitted RAM extent. Firmware tables
// are never edited. Holes, MMIO, display apertures and mixed permissions stay.
#ifndef NATIVE_LARGE_H
#define NATIVE_LARGE_H
static unsigned merged_2m,merged_1g;

// Require identical flags except accessed/dirty, which are accumulated.
// PAT moves from bit 7 to bit 12 when converting 4 KiB leaves.
static uint64_t ram_leaf(uint64_t parent,uint64_t base,unsigned shift,uint64_t mask){
    const uint64_t nx=UINT64_C(1)<<63;
    uint64_t table=parent&mask;
    if(!table||table>=(1ULL<<47)||(parent&0x83)!=3||
       (parent&~(mask|nx|0x7fULL)))return 0;
    const uint64_t *child=(const uint64_t *)(uintptr_t)table;
    uint64_t stride=1ULL<<(shift-9),first=child[0]&~0x60ULL,ad=0;
    uint64_t flags=first^base;
    if((flags&3)!=3||(flags&~(nx|(shift==21?0x1ffULL:0x11ffULL)))||
       (shift==30&&!(flags&128)))return 0;
    for(unsigned i=0;i<512;i++){
        uint64_t e=child[i];
        if((e&~0x60ULL)!=first+i*stride)return 0;
        ad|=e&0x60;
    }
    if(!(parent&4))flags&=~4ULL;
    if(shift==21)flags|=(flags&128)<<5;
    return base|flags|ad|(parent&nx)|128;
}

// Copy only the path from the first shared ancestor to the changed leaf.
// A failed allocation leaves both the original and current mappings intact.
static int ram_promote(MemoryTypes *m,uint64_t original,uint64_t base,unsigned shift){
    uint64_t *link=&m->root,*shared=NULL;
    unsigned depth=0;
    for(int level=39;level>=(int)shift;level-=9){
        uint64_t table=*link&m->mask;
        if(!table||table>=(1ULL<<47))return 0;
        if(!shared&&table==original){shared=link;depth=level;}
        unsigned index=(base>>level)&511;
        original=((uint64_t *)(uintptr_t)original)[index]&m->mask;
        link=(uint64_t *)(uintptr_t)table+index;
        if((*link&0x83)!=3)return 0;
    }
    uint64_t leaf=ram_leaf(*link,base,shift,m->mask);
    if(!leaf)return 0;
    if(shared){
        uint64_t copy=pages_get(1+(depth-shift)/9,0);
        if(!copy)return 0;
        link=shared;
        for(int level=depth;level>=(int)shift;level-=9,copy+=4096){
            __builtin_memcpy((void *)(uintptr_t)copy,(void *)(uintptr_t)(*link&m->mask),4096);
            *link=copy|(*link&~m->mask);
            link=(uint64_t *)(uintptr_t)copy+((base>>level)&511);
        }
    }
    *link=leaf;
    return 1;
}
static void ram_large_start(void){
    if(!policy.root)return;
    uint64_t cr3,cr4;
    __asm__ volatile("mov %%cr3,%0;mov %%cr4,%1":"=r"(cr3),"=r"(cr4));
    if((cr4&(1ULL<<17))||(cr3&policy.mask)!=policy.root)return;
    MemoryTypes next=policy;
    int giga=(cpu_leaf(0x80000001,0).d>>26)&1;
    const uint64_t small=1ULL<<21,large=1ULL<<30;
    for(unsigned i=0;i<used_ranges;i++){
        uint64_t lo=ranges[i].first<<12,end=ranges[i].end<<12;
        for(uint64_t a=(lo+small-1)&~(small-1);a+small<=end;a+=small){
            if(giga&&!(a&(large-1))&&a+large<=end&&ram_promote(&next,policy.root,a,30)){
                merged_1g++;a+=large-small;continue;
            }
            merged_2m+=ram_promote(&next,policy.root,a,21);
        }
    }
    if(next.root!=policy.root){
        __asm__ volatile("mfence; mov %0,%%cr4; mov %1,%%cr3; mov %2,%%cr4"
                         ::"r"(cr4&~128ULL),"r"(next.root|(cr3&0x18)),"r"(cr4):"memory");
        policy.root=next.root;
    }
}
#endif
