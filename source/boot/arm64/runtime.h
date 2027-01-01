#include "core/memory/pages.h"
#include "core/memory/lines.h"
#include "core/timers/duration.h"
static inline UINT64 ticks(void){return arm_ticks();}
static inline UINT64 ordered_time(void){return ticks();}
#include "core/timers/timer.h"
// The next compare is programmed once, with IRQs masked just before WFI.
static void timer_rearm(void){}
static void stop(const char *why){
    arm_log(why);
    for(;;)__asm__ volatile("wfi");
}
#include "core/io.h"
#include "core/task.h"
#include "network/wire.h"
static uint32_t mm32(volatile uint8_t *p,unsigned off){return *(volatile uint32_t *)(p+off);}
static void fence(void){dma_release();}
// Device I/O uses the uncached direct window. The shared allocator checks
// this once per allocation. CPU stacks and scheduling state stay cached.
static int cache_dma(const void *p,uint64_t bytes,int strict){
    (void)strict;
    return arm_dma_window(p,bytes);
}
#include "core/memory/dma_pages.h"
typedef struct {unsigned line;} IntxSource;
static volatile UINT64 usb_irqs;
#include "filesystem/disk.h"
#include "drivers/gpu/pointer.h"
#include "io.h"
static void arm_io_start(void){
    uint64_t first=ARM_RAM_BASE+boot_pages*4096;
    if(first>=IO_BASE||!pages_add(first,(IO_BASE-first)/4096)||
       !pages_add_dma(IO_BASE,IO_PAGES))stop("No I/O memory");
    io_park=task_park;
    board_io_start();
}
