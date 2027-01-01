#include "core/memory/pages.h"
#include "core/memory/lines.h"
#include "core/timers/duration.h"
static inline UINT64 ticks(void){return arm_ticks();}
static inline UINT64 ordered_time(void){return ticks();}
#include "core/timers/timer.h"
// Deferred work shares the final compare before idle. A direct timer must
// also be able to preempt an active foreground turn.
static void timer_rearm(void){
    if(timers.direct&&timers.head)arm_alarm(timers.head->due);
}
void arm_timer_irq(void){
    if(!timers.direct)return;
    uint64_t now=arm_ticks();
    NativeTimer *next=queue_irq(&timers,&now,arm_ticks);
    if(next)arm_alarm(next->due);
}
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
void *arm_dma_pages(uint32_t key,unsigned count){return dma_pages(key,count);}
void arm_dma_free(void *p){pages_put((uintptr_t)p);}
typedef struct {unsigned line;} IntxSource;
volatile uint64_t usb_irqs;
volatile uint32_t usb_notices[3];
#include "filesystem/disk.h"
// Both boards can boot without a scanout. Allocate the offscreen surface only then.
static int arm_screen(void){
    if(screen.pixels)return 1;
    enum { W=1024,H=768 };
    uint32_t *ram=(void *)(uintptr_t)pages_get(W*H/1024,0);
    if(!ram)stop("No display memory");
    memset(ram,0,W*H*4);
    screen=(Display){ram,W,H,W,0};
    arm_log("Offscreen desktop\n");
    return 0;
}
#include "io.h"
static int probe_step_arm(void *ctx,Engine *turn){
    uint64_t end=*(uint64_t *)ctx;
    if(arm_probe_done(!tick_before(turn->now,end))){
        // A clock may arrive after the first desktop frame.
        refresh=1;desk.dirty=1;
        return IO_DONE;
    }
    engine_until(turn,end);
    io_listen(&io_slots[WAKE_BOARD]);
    return IO_PENDING;
}
static __attribute__((cold)) void arm_io_start(void){
    uint64_t first=ARM_RAM_BASE+boot_pages*4096;
    if(first>=IO_BASE||!pages_add(first,(IO_BASE-first)/4096)||
       !pages_add_dma(IO_BASE,IO_PAGES))stop("No I/O memory");
    io_park=task_park;
    unsigned timeout=arm_probe_start();
    if(timeout){
        static IoWork probe;
        static uint64_t end;
        end=ticks()+ticks_ms(timeout);
        if(!io_submit(&probe,probe_step_arm,&end,&probe))arm_probe_done(1);
    }
    board_io_start();
}
