#include "../../drivers/gpu/intel/family.h"
// Install a private identity mapping after ExitBootServices and before
// starting the APs. Only the boot CPU writes the display.
static const char *display_request="firmware";
typedef struct { uint64_t first,end; unsigned used,tables; } DisplayRange;

// Reject aliases of the framebuffer, and record every PAT index in use.
// The four-level walk is bounded even for malformed or recursive maps.
static int scan_pat(const MemoryTypes *m,DisplayRange *s,uint64_t table,
                    uint64_t prefix,unsigned shift){
    if(!table||table>=(1ULL<<47)||++s->tables>32768)return 0;
    const uint64_t *entries=(const uint64_t *)(uintptr_t)table;
    for(unsigned i=0;i<512;i++){
        uint64_t e=entries[i];
        if(!(e&1))continue;
        uint64_t linear=prefix|((uint64_t)i<<shift);
        if(shift>12&&!(e&128)){
            if(!scan_pat(m,s,e&m->mask,linear,shift-9))return 0;
            continue;
        }
        if(shift==39)return 0;
        uint64_t size=1ULL<<shift,phys=e&m->mask&~(size-1);
        if(phys<s->end&&phys+size>s->first&&phys!=linear)return 0;
        unsigned index=((e>>3)&3)|(((e>>(shift==12?7:12))&1)<<2);
        s->used|=1u<<index;
    }
    return 1;
}
static unsigned wc_slot(uint64_t pat,unsigned used){
    for(unsigned i=0;i<8;i++)if(((pat>>(8*i))&255)==MT_WC)return i;
    // Only reuse an unused duplicate in the upper half of the default PAT.
    for(unsigned i=4;i<8;i++)
        if(!(used&(1u<<i))&&((pat>>(8*i))&255)==((pat>>(8*(i-4)))&255))return i;
    return 8;
}
// Copy one child table, expanding a large leaf only where necessary.
// Retain NX, permissions and the original memory type on every neighbor.
static void clone_child(uint64_t *entry,uint64_t *dst,unsigned shift,uint64_t mask){
    uint64_t e=*entry;
    if(e&128){
        uint64_t base=e&mask&~((1ULL<<shift)-1),flags=e&~mask;
        if(shift==21)flags=(flags&~128ULL)|((e&4096)>>5);
        else flags|=e&4096;
        for(unsigned j=0;j<512;j++)dst[j]=(base+((uint64_t)j<<(shift-9)))|flags;
        *entry=(uintptr_t)dst|(e&7);
    }else{
        cp((UINT8 *)dst,(const UINT8 *)(uintptr_t)(e&mask),4096);
        *entry=(uintptr_t)dst|(e&~mask);
    }
}
// A single 1 GiB window covers the supported display aperture. Reserve
// exactly three upper tables and one PT per touched 2 MiB interval.
static int display_clone(MemoryTypes *m,DisplayRange s,uint64_t *root,unsigned slot){
    uint64_t a=s.first;
    if(slot>=8||a>=s.end||((a|s.end)&4095)||a>>30!=(s.end-1)>>30||
       span_type(m,a,s.end-a)!=MT_UC)return 0;
    cp((UINT8 *)root,(const UINT8 *)(uintptr_t)m->root,4096);
    uint64_t *pdpt=root+512,*pd=pdpt+512,*pt=pd+512;
    clone_child(root+((a>>39)&511),pdpt,39,m->mask);
    clone_child(pdpt+((a>>30)&511),pd,30,m->mask);
    while(a<s.end){
        clone_child(pd+((a>>21)&511),pt,21,m->mask);
        do{
            uint64_t *e=pt+((a>>12)&511);
            *e=(*e&~0x98ULL)|((slot&3)<<3)|((slot&4)<<5);
            a+=4096;
        }while(a<s.end&&(a&0x1fffff));
        pt+=512;
    }
    m->root=(uintptr_t)root;
    m->pat=(m->pat&~(255ULL<<(8*slot)))|(1ULL<<(8*slot));
    return span_type(m,s.first,s.end-s.first)==MT_WC;
}
static int display_aperture(uint64_t fb,uint64_t bytes){
    for(unsigned i=0;i<device_count;i++){
        const Device *d=devices+i;
        if(d->class_rev>>24!=3)continue;
#ifdef NATIVE_MULTIBOOT
        // The boot display stays live. Check memory decoding without resizing its BARs.
        if(!(pci_read(d->key,4)&2))continue;
#else
        if(!d->assigned)continue;
#endif
#ifdef NATIVE_VM_TEST
        if(d->id==0x11111234&&pci_base(d,0)==fb&&bytes<=16*1024*1024)return 1;
#endif
        // Skylake GT2 graphics aperture. BAR0 holds the registers.
        if(skylake_programmable(d->id)&&pci_base(d,2)==fb&&(d->bar[2]&9)==8&&
           (!d->length[2]||bytes<=d->length[2]))return 1;
    }
    return 0;
}
static __attribute__((cold)) void display_cache_start(void){
    uint64_t fb=(uintptr_t)screen.pixels,bytes=frame_bytes();
    // The Multiboot framebuffer may only have become addressable after boot_ram.
    if(mapping_types->root)frame_type=span_type(mapping_types,fb,bytes);
    if(!policy.root||frame_type!=MT_UC||!bytes||bytes>64*1024*1024||
       ((fb|bytes)&4095)||!display_aperture(fb,bytes)||!worker_count)return;
    uint64_t cr3,cr4;
    __asm__ volatile("mov %%cr3,%0;mov %%cr4,%1":"=r"(cr3),"=r"(cr4));
    if(cr4&(1ULL<<17))return; // PCID not used by this boot path.
    DisplayRange s={fb,fb+bytes,0,0};
    display_request="mapping retained";
    if((fb>>30)!=((s.end-1)>>30)||!scan_pat(&policy,&s,policy.root,0,39))return;
    unsigned slot=wc_slot(policy.pat,s.used);
    if(slot==8)return;
    unsigned count=4+((s.end-1)>>21)-(fb>>21);
    uint64_t base=pages_get(count,0);
    if(!base)return;
    MemoryTypes next=policy;
    if(!display_clone(&next,s,(uint64_t *)(uintptr_t)base,slot)){
        pages_put(base);return;
    }
    // The new entry was unused, so no live translation changes type during
    // the PAT update. Drop global translations as well when switching roots.
    if(next.pat!=policy.pat){
        __asm__ volatile("wrmsr"::"c"(0x277),"a"((UINT32)next.pat),
                         "d"((UINT32)(next.pat>>32)):"memory");
        if(cpu_counter(0x277)!=next.pat){pages_put(base);return;}
    }
    for(unsigned i=0;i<worker_count;i++){
        speed_pages[i][AP_PAT/4]=(UINT32)next.pat;
        speed_pages[i][(AP_PAT+4)/4]=(UINT32)(next.pat>>32);
    }
    uint64_t root=base|(cr3&0x18);
    __asm__ volatile("mfence; mov %0,%%cr4; mov %1,%%cr3; mov %2,%%cr4"
                     ::"r"(cr4&~128ULL),"r"(root),"r"(cr4):"memory");
    policy=next;
    frame_type=span_type(&policy,fb,bytes);
    display_request="Native PAT";
}
