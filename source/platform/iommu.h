// Read-only firmware handoff. Native keeps the final UEFI map and never
// recycles these table pages. Refuse device MMIO and allocator-owned RAM.
static const UINT8 *io_map;
static struct {
    uint64_t base;
    const UINT8 *scope;
    unsigned amd,eligible;
} remapper;
static UINTN io_bytes,io_stride;
static const volatile uint64_t *iommu_page(uint64_t a){
    if(!a||(a&4095)||a>=(1ULL<<47))return NULL;
    for(UINTN off=0;off<io_bytes;off+=io_stride){
        const EFI_MEMORY_DESCRIPTOR *m=(const void *)(io_map+off);
        if(a<m->PhysicalStart||(a-m->PhysicalStart)/4096>=m->NumberOfPages)continue;
        switch(m->Type){
        case EfiReservedMemoryType:case EfiBootServicesData:case EfiRuntimeServicesData:
        case EfiACPIReclaimMemory:case EfiACPIMemoryNVS:case EfiLoaderData:
            if(span_type(mapping_types,a,4096)==MT_WB)
                return (const volatile uint64_t *)(uintptr_t)a;
        }
        break;
    }
    return NULL;
}
#include "../core/memory/iommu.h"

// Only use PCI requesters that the firmware assigns to this unit. The
// variable-length entries and range pairs are validated once at discovery.
static inline int remap_covers(unsigned rid){
    const uint8_t *p=remapper.scope;
    if(!p)return 1; // VT-d INCLUDE_PCI_ALL
    unsigned n=u16le(p+2);
    if(!remapper.amd){
        for(unsigned i=16;i<n;i+=p[i+1])
            if(p[i]==1&&p[i+1]==8&&p[i+5]==rid>>8&&p[i+6]==((rid>>3)&31)&&p[i+7]==(rid&7))return 1;
    }else{
        for(unsigned i=p[0]==16?24:40;i<n;){
            unsigned kind=p[i],first=u16le(p+i+1);
            i+=4u<<(kind>>6);
            if(kind==1||((kind==2||kind==0x46)&&rid==first))return 1;
            if(kind==3||kind==0x47){
                if(rid>=first&&rid<=u16le(p+i+1))return 1;
                i+=4;
            }
        }
    }
    return 0;
}
static int iommu_block(uint16_t rid,uint64_t a,uint64_t end){
    (void)rid;(void)a;(void)end;
    return 0;
}
// VT-d 5.0 sections 9-11 and AMD 48882 sections 2-3. Read after
// ExitBootServices, since firmware may change the mode during handoff.
static int iommu_registers(uint64_t base,unsigned amd,DmaUnit *u){
    if(!base||(base&4095)||span_type(mapping_types,base,4096)!=MT_UC)return -1;
    const volatile uint64_t *regs=(const volatile uint64_t *)(uintptr_t)base;
    if(amd){
        uint64_t control=regs[3];
        if(control==UINT64_MAX)return -1;
        if(!(control&1))return 0;
        if((control>>34)&7)return -1; // segmented device table
        u->root=regs[0];
        if(u->root&~(IO_ADDRESS|511))return -1;
    }else{
        const volatile uint32_t *r=(const volatile uint32_t *)regs;
        uint32_t status=r[0x1c/4];
        if(!r[0]||r[0]==UINT32_MAX||(status&(1u<<25)))return -1; // remapped interrupts
        u->cap=regs[1];u->ext=regs[2];
        if((u->cap&(3ull<<5))&&(r[0x64/4]&1))return -1; // protected memory
        if(!(status>>31))return 0;
        if(!(status&(1u<<30)))return -1;
        u->root=regs[4];
        if(u->root&~IO_ADDRESS)return -1; // only legacy root tables
    }
    u->amd=amd;
    return (u->root&IO_ADDRESS)?1:-1;
}
static void iommu_start(const EFI_MEMORY_DESCRIPTOR *map,UINTN bytes,UINTN stride){
    remapper.eligible=0;
    dma_guard.allows=iommu_block;
    dma_guard.mode="blocked / invalid ACPI";
    if(boot_acpi!=1||stride<sizeof(*map)||bytes%stride)return;
    const UINT8 *t=boot_iommu;
    if(!t){dma_guard.mode="direct / no DMAR or IVRS";dma_guard.allows=NULL;return;}
    UINT32 size=u32le(t+4);
    if(size<48||!acpi_valid(t,size))return;
    unsigned amd=t[0]=='I',seen=0,simple=1;
    io_map=(const UINT8 *)map;io_bytes=bytes;io_stride=stride;
    for(UINT32 off=48;off<size;){
        const UINT8 *p=t+off;
        if(size-off<4)return;
        unsigned type=amd?p[0]:u16le(p),n=u16le(p+2);
        if(n<4||n>size-off)return;
        off+=n;
        // Reserved-memory requirements need their own scope parser.
        if(amd?(type>=0x20&&type<=0x22):type==1)simple=0;
        if(amd?(type!=0x10&&type!=0x11&&type!=0x40):type!=0)continue;
        unsigned header=amd?(type==0x10?24:40):16;
        if(n<header)return;
        if(u16le(p+(amd?16:6)))continue; // Native enumerates PCI segment zero.
        uint64_t base=u64le(p+8);
        if(!seen||!amd||base!=remapper.base)seen++;
        remapper.base=base;remapper.amd=amd;
        remapper.scope=NULL;
        if(!amd&&!(p[4]&1)){
            remapper.scope=p;
            for(unsigned i=header;i<n;){
                if(n-i<8||p[i+1]<8||p[i+1]>n-i){simple=0;break;}
                i+=p[i+1];
            }
        }
        DmaUnit unit={0};
        int active=iommu_registers(u64le(p+8),amd,&unit);
        if(active<0){dma_guard.mode="blocked / unsupported IOMMU";return;}
        if(amd){
            remapper.scope=p;
            // Aliases change the requester ID. Settings for special interrupt
            // delivery cannot be discarded when building a new device table.
            for(unsigned i=header;i<n;){
                unsigned kind=p[i],len=4u<<(kind>>6);
                if(len>n-i||(kind>3&&kind!=0x40&&kind!=0x46&&kind!=0x47&&kind!=0x48)){
                    if(active)return;
                    simple=0;break;
                }
                if(p[i+3]||((kind==0x46||kind==0x47)&&u32le(p+i+4)))simple=0;
                i+=len;
                if(kind==3||kind==0x47){
                    if(n-i<4||p[i]!=4||u16le(p+i+1)<u16le(p+i-len+1))return;
                    i+=4;
                }
            }
        }
        if(!active||dma_count>=seen)continue;
        if(!dma_units){
            // Allocate only when translation is active. Bound by ACPI size.
            unsigned pages=((size-48)/16*sizeof(DmaUnit)+4095)/4096;
            dma_units=(void *)(UINTN)pages_get(pages,0);
            if(!dma_units){dma_guard.mode="blocked / no IOMMU memory";return;}
        }
        dma_units[dma_count++]=unit;
    }
    if(!seen)return;
    remapper.eligible=simple&&seen==1;
    dma_guard.mode=amd?(dma_count?"AMD-Vi / identity checks":"AMD-Vi / direct"):
                       (dma_count?"VT-d / identity checks":"VT-d / direct");
    dma_guard.allows=dma_count?dma_inherited:NULL;
}
