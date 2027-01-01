// Synthetic identity mappings. No MSRs or physical addresses are accessed.
#include <stdio.h>
#include <assert.h>
#include "native.c"
#include "boot/x86/multiboot/info.h"
#include "boot/x86/multiboot/paging.h"
char image_end[1];
_Alignas(4096) uint64_t tables[512];
static uint64_t pml4[512] __attribute__((aligned(4096)));
static uint64_t pdpt[512] __attribute__((aligned(4096)));
static uint64_t pd[512] __attribute__((aligned(4096)));
static uint64_t pt[512] __attribute__((aligned(4096)));
static uint64_t copy_tables[5*512] __attribute__((aligned(4096)));
static void test_boot_ram(void){
    // Deliberately unordered, with an EFI stride larger than our descriptor.
    struct Record {EFI_MEMORY_DESCRIPTOR m; uint64_t padding[2];};
    struct Record map[4]={0};
    const unsigned start[]={0x428000,0x3ff000,0x44f000,0x408000};
    const unsigned count[]={39,9,18,32};
    for(unsigned i=0;i<4;i++){
        map[i].m=(EFI_MEMORY_DESCRIPTOR){.Type=EfiConventionalMemory,.Attribute=EFI_MEMORY_WB,
            .PhysicalStart=start[i],.NumberOfPages=count[i]};
    }
    boot_ram(&map[0].m,sizeof map,sizeof *map);
    // All 98 eligible pages, including the former 49 NX64 slots, are usable.
    assert(managed==98&&available==98&&!skipped);
    uint64_t page[98];
    unsigned char seen[98]={0};
    for(unsigned i=0;i<98;i++){
        uint64_t a=page[i]=pages_get(1,i&1);
        assert(a>=0x3ff000&&a<0x461000);
        unsigned index=(a-0x3ff000)/4096;
        assert(!seen[index]);seen[index]=1;
    }
    assert(!pages_get(1,0)&&!available);
    for(unsigned i=0;i<98;i++)assert(pages_put(page[i]));
    used_ranges=managed=available=skipped=0;
    map[0].m.Attribute|=EFI_MEMORY_RUNTIME;
    map[1].m.Type=EfiReservedMemoryType;
    map[2].m.Attribute=EFI_MEMORY_UC;
    boot_ram(&map[0].m,sizeof map,sizeof *map);
    assert(managed==32&&available==32&&!skipped);
    assert(pages_get(32,0)==0x408000&&pages_put(0x408000));
    used_ranges=managed=available=skipped=0;
    puts("PASS full conventional RAM, reserved and runtime exclusions, DMA32 and ordinary allocations");
}
static void test_large(void){
    MemoryTypes m={.root=(uintptr_t)pml4,.mask=0x000ffffffffff000ULL};
    pml4[0]=(uintptr_t)pdpt|3;
    pdpt[0]=(uintptr_t)pd|3;
    pd[2]=(uintptr_t)pt|3;
    for(unsigned i=0;i<512;i++)pt[i]=(0x400000ULL+(i<<12))|0x83;
    pt[1]|=0x60;
    assert(ram_leaf(pd[2],0x400000,21,m.mask)==0x4010e3);
    pt[33]|=1ULL<<63;
    assert(!ram_leaf(pd[2],0x400000,21,m.mask));
    pt[33]^=1ULL<<63;pt[44]^=0x80;
    assert(!ram_leaf(pd[2],0x400000,21,m.mask));
    pt[44]^=0x80;pt[55]^=2;
    assert(!ram_leaf(pd[2],0x400000,21,m.mask));
    pt[55]^=2;pt[77]^=1;
    assert(!ram_leaf(pd[2],0x400000,21,m.mask));
    pt[77]^=1;
    assert(!ram_promote(&m,m.root,0x400000,21)&&m.root==(uintptr_t)pml4);
    assert(pages_add((uintptr_t)copy_tables,5));
    assert(ram_promote(&m,(uintptr_t)pml4,0x400000,21));
    assert(m.root==(uintptr_t)copy_tables&&available==2&&copy_tables[1026]==0x4010e3);
    assert(pd[2]==((uintptr_t)pt|3));
    for(unsigned i=0;i<512;i++)pd[i]=(0x40000000ULL+((uint64_t)i<<21))|0x83;
    pdpt[1]=(uintptr_t)pd|3;
    assert(ram_leaf(pdpt[1],0x40000000,30,m.mask)==0x40000083);
    pd[511]=0;assert(!ram_leaf(pdpt[1],0x40000000,30,m.mask));
    assert(pages_put((uintptr_t)copy_tables));
    used_ranges=managed=available=0;
    __builtin_memset(pd,0,sizeof pd);__builtin_memset(pt,0,sizeof pt);
    puts("PASS 2 MiB and 1 GiB promotion, private path, holes, permissions and cache attributes");
}
static void frame_tag(unsigned bits,unsigned upper,unsigned limit){
    // A 1024-pixel row with 64 bytes of padding, starting inside a PCI aperture.
    static uint32_t tags[]={
        96,0, 6,40,24,0, 0x100000,0,0x4000000,0,1,0,
        8,38,0x10104,0,4160,1024,768,0x120,0x08080810,0x800, 0,8
    };
    tags[15]=upper;
    info=(BootInfo){0};
    screen=(Display){0};
    mb_parse((const uint8_t *)tags,bits);
    uint64_t end=1ULL<<limit,bytes=frame_bytes();
    assert(mb_range(end-bytes,bytes)&&!mb_range(end-bytes+4,bytes));
}
static void test_high_frame(void){
    frame_tag(0,0,32);
    frame_tag(32,0,32);
    frame_tag(52,0x3800,47);
    frame_tag(46,0x3800,46);
    uint64_t fb=0x380000010104ULL,bytes=4160*768;
    assert((uintptr_t)screen.pixels==fb&&screen.pitch==1040&&frame_bytes()==bytes);
    assert(info.reserved[2].first==(fb&~4095ULL)&&info.reserved[2].end==((fb+bytes+4095)&~4095ULL));
    assert(!mb_range(UINT64_MAX-3,bytes)&&!mb_range(fb,0));
    used_ranges=managed=available=0;
    policy=(MemoryTypes){0};
    assert(pages_add((uintptr_t)copy_tables,2));
    inherited_types=(MemoryTypes){.root=(uintptr_t)tables,.mask=(1ULL<<46)-4096,.def=MT_UC,.pat=MT_WB};
    mapping_types=&inherited_types;
    assert(span_type(mapping_types,fb,bytes)==MT_UNKNOWN);
    assert(mb_map_range(fb,bytes)&&!available);
    display_cache_start();
    assert(frame_type==MT_UC&&mb_map_range(fb,bytes));
    assert(!mb_map_range(1ULL<<46,4096));
    puts("PASS high Multiboot framebuffer, padded pitch, physical bounds and cache detection");
}
int main(void){
    test_large();
    test_boot_ram();
    assert(!policy.root&&cache_mmio(0x400000,4096));
    pml4[0]=(uintptr_t)pdpt|3;
    pdpt[0]=(uintptr_t)pd|3;
    pdpt[1]=0x40000083;
    pd[1]=0x200083;
    pd[2]=(uintptr_t)pt|3;
    pt[0]=0x400003;
    pt[1]=0x401083;
    pt[2]=0x402003;
    policy=(MemoryTypes){.root=(uintptr_t)pml4,.mask=0x000ffffffffff000ULL,
        .def=MT_WB,.pat=0x0007040100070406ULL};
    assert(span_type(&policy,0x40000000,1ULL<<30)==MT_WB);
    assert(span_type(&policy,0x200000,0x201000)==MT_WB);
    assert(span_type(&policy,0x401000,4096)==MT_WC);
    assert(span_type(&policy,0x400fff,2)==MT_MIXED);
    assert(span_type(&policy,0x403000,4096)==MT_UNKNOWN);
    assert(span_type(&policy,0x400000,UINT64_MAX)==MT_UNKNOWN);
    pd[1]|=4096;
    assert(span_type(&policy,0x200000,4096)==MT_WC);
    pd[1]=0x200083;
    pt[3]=0x402003;
    assert(!cache_mmio(0x403000,4096)&&!cache_dma((void*)0x403000,4096,0));
    pt[3]=0x403001;
    assert(span_type(&policy,0x403000,4096)==MT_UNKNOWN);
    cache_add_ram(0x400000,4);
    assert(managed==2&&used_ranges==2&&cache_excluded==2);
    assert(pages_get(1,1)==0x400000&&pages_get(1,1)==0x402000&&!pages_get(1,1));
    assert(!region_add(&policy,0x301000,(policy.mask&~0xfffffULL)|2048));
    assert(region_add(&policy,0x300000|MT_WT,(policy.mask&~0xfffffULL)|2048));
    assert(region_add(&policy,0x200000|MT_WB,(policy.mask&~0x1fffffULL)|2048));
    assert(span_type(&policy,0x300000,4096)==MT_WT);
    assert(span_type(&policy,0x200000,0x200000)==MT_MIXED);
    assert(region_add(&policy,0x300000|MT_UC,(policy.mask&~0xfffffULL)|2048));
    assert(cache_mmio(0x300000,0x100000)&&!cache_mmio(0x2fffff,2));
    assert(effective_type(MT_WC,MT_WB)==MT_WC);
    assert(effective_type(MT_UC,MT_WB)==MT_UC);
    assert(effective_type(MT_UC,MT_WC)==MT_WC);
    MemoryTypes clone=policy;
    clone.def=MT_UC;clone.count=0;
    clone.pat=0x0007040600070406ULL;
    DisplayRange region={0x401ff000,0x40201000,0,0};
    assert(scan_pat(&clone,&region,clone.root,0,39));
    unsigned slot=wc_slot(clone.pat,region.used);
    assert(slot==5&&wc_slot(clone.pat,255)==8);
    assert(display_clone(&clone,region,copy_tables,slot));
    assert(span_type(&clone,region.first,8192)==MT_WC);
    assert(span_type(&clone,region.first-4096,4096)==MT_UC);
    assert(span_type(&clone,region.end,4096)==MT_UC);
    assert(pdpt[1]==0x40000083&&policy.root==(uintptr_t)pml4);
    pdpt[2]=pdpt[1];
    assert(!scan_pat(&policy,&region,policy.root,0,39));
    puts("PASS 4K/2M/1G pages, PAT, MTRR boundaries, WB-only pool and MMIO guards");
    test_high_frame();
}
