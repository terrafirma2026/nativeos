// i686 platform services for the shared PCI drivers.
// Only identity-addressable MMIO and DMA32 pages can be handed to this CPU.
#include "platform/acpi_tables.h"
#include "core/memory/lines.h"
static void stop(const char *why){mb_fail(why);}
#include "core/io.h"
#include "core/task.h"
static void fence(void){dma_release();}
static int cache_mmio(UINT64 base,UINT64 bytes){
    if(!mb_map_range(base,bytes))return 0;
    for(unsigned i=0;i<used_ranges;i++)
        if(base<ranges[i].end*4096&&base+bytes>ranges[i].first*4096)return 0;
    return 1;
}
#include "core/memory/mtrr.h"
static MemoryTypes physical_types;
static const MemoryTypes *mapping_types;
static void cache_direct(unsigned features){
    unsigned cr0;
    __asm__ volatile("mov %%cr0,%0":"=r"(cr0));
    // No paging or PAT translation on this path. Require enabled caches.
    if((cr0&0xe0000000u)||!(features&(1u<<12)))return;
    unsigned bits=cpu_physical_bits();
    if(!bits)bits=features&64?36:32;
    if(mtrr_snapshot(&physical_types,bits))mapping_types=&physical_types;
}
static int cache_dma(const void *p,UINT64 n,int strict){
    return !strict||span_type(mapping_types,(UINTN)p,n)==MT_WB;
}
#include "core/memory/dma_pages.h"
static int clock_ready;
static int device_dma_ready(void){return clock_ready;}
#include "drivers/network/ethernet/controller.h"
#include "platform/mmio.h"
#include "core/interrupts/device_irq.h"
typedef struct {unsigned line;} IntxSource;
#include "core/interrupts/routes.h"
#include "ui/adapters/network.h"
#include "network/wired.h"
static int power_pending;
#include "core/cpu/seed.h"
#include "drivers/network/wifi/radio.h"
#include "drivers/network/wifi/events.h"
static void save_sound(void);
#include "drivers/audio/hda.h"
#include "drivers/usb/xhci/irq.h"
#ifdef NATIVE_MULTIBOOT
#define usb_log mb_log
#endif
#include "drivers/usb/xhci/xhci.h"
#include "drivers/audio/router.h"

static Area mb_ring __attribute__((aligned(4096)));
static void start_io(void){
    unsigned a,b,c,d;
    __cpuid(1,a,b,c,d);
    // Until the i686 mapper supports DMA remapping, leave those controllers untouched.
    if(boot_acpi!=1||boot_iommu||!(d&512)||!(d&32))return;
    cache_direct(d);
    __asm__ volatile("rdmsr":"=a"(a),"=d"(d):"c"(0x1b));
    if(d||(a&0xc00)!=0x800)return;
    local_apic=(void *)(a&~4095u);
    if(!local_apic)return;
    cpu_topology.location[0].hardware_id=local_apic[8]>>24;
    local_apic[0xf0/4]=0x100|VECTOR_SPURIOUS;
    local_apic[0x80/4]=0;
    clock_ready=1;
    io_park=task_park;
    ring=&mb_ring;
}
