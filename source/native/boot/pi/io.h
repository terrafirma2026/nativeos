// Adapt NativeOS's shared I/O tasks and xHCI driver to the Pi bridge and GIC.
#include "core/memory/pages.h"
#include "core/memory/lines.h"
#include "core/timers/duration.h"
static inline UINT64 ticks(void){return pi_ticks();}
static inline UINT64 ordered_time(void){return ticks();}
#include "core/timers/timer.h"
// The next compare is programmed once, with IRQs masked just before WFI.
static void timer_rearm(void){}
static void stop(const char *why){
    pi_log(why);
    for(;;)__asm__ volatile("wfi");
}
#include "core/io.h"
#include "core/task.h"
#include "network/wire.h"
static uint32_t mm32(volatile uint8_t *p,unsigned off){return *(volatile uint32_t *)(p+off);}
static void fence(void){dma_release();}
// PCIe xHCI uses the uncached direct window. The shared allocator checks
// this once per allocation. CPU stacks and scheduling state stay cached.
static int cache_dma(const void *p,uint64_t bytes,int strict){
    (void)strict;
    return pi_dma_window(p,bytes);
}
#include "core/memory/dma_pages.h"
typedef struct {unsigned line;} IntxSource;
static volatile UINT64 usb_irqs;
#include "filesystem/disk.h"
#include "drivers/gpu/pointer.h"
static volatile uint32_t *iman;
static volatile uint8_t *mapped(Device *d,unsigned index,unsigned bytes){
    return !index&&bytes<=d->length[0]?(volatile uint8_t *)pi_host.mmio:NULL;
}
static unsigned pci_read(unsigned key,unsigned off){
    return key==pi_host.endpoint.key?*(volatile uint32_t *)(pi_host.cfg+off):~0u;
}
static void pci_write16(unsigned key,unsigned off,unsigned value){
    if(key==pi_host.endpoint.key&&off==4)*(volatile uint32_t *)(pi_host.cfg+off)=value&65535;
}
static int usb_irq_start(Device *d,unsigned *mode,IntxSource *pin,volatile UINT32 *reg){
    if(d!=&pi_host.endpoint||!pi_host.irq)return 0;
    iman=reg;
    if(!pi_intx(1)){iman=NULL;return 0;}
    pin->line=pi_host.irq;
    *mode=IRQ_INTX;
    pci_write16(d->key,4,pci_read(d->key,4)&~0x400u);
    return !(pci_read(d->key,4)&0x400);
}
static int usb_irq_stop(Device *d,unsigned *mode,IntxSource *pin){
    if(!*mode)return 1;
    pci_write16(d->key,4,pci_read(d->key,4)|0x400);
    if(pin->line!=pi_host.irq||!pi_intx(0))return 0;
    iman=NULL;*mode=0;
    return 1;
}
void pi_xirq(void){
    if(iman&&(*iman&1)){*iman=3;usb_irqs++;}
}
#define usb_log pi_log
#define USB_AUDIO_ONLY
#include "drivers/audio/session.h"
#include "drivers/usb/xhci/xhci.h"
#include "drivers/usb/host/bind.h"
static void save_sound(void){} // Session preferences, like i686.
#include "drivers/audio/router.h"

static int header_step(void *ctx,Engine *turn){
    uint64_t end=*(uint64_t *)ctx;
    if(pi_header_done(!tick_before(turn->now,end))){
        // A clock may arrive after the first desktop frame.
        refresh=1;desk.dirty=1;
        return IO_DONE;
    }
    engine_due(turn,end);
    return IO_PENDING;
}
static void pi_io_start(void){
    uint64_t first=boot_pages*4096;
    if(first>=IO_BASE||!pages_add(first,(IO_BASE-first)/4096)||
       !pages_add_dma(IO_BASE,IO_PAGES))stop("No I/O memory");
    io_park=task_park;
    if(pi_header_start()){
        static IoWork job;
        static uint64_t end;
        end=ticks()+ticks_ms(100);
        if(!io_submit(&job,header_step,&end,&job))pi_header_done(1);
    }
    if(pi_host.cfg)usb_online(&pi_host.endpoint,&pi_host.endpoint,pi_host.index);
}
