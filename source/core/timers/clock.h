// One-shot timers. On CPUs with TSC deadline, program an absolute timestamp.
// QEMU TCG uses a local APIC countdown calibrated against the same TSC.
// See Intel SDM vol. 3A, Local APIC timer and interrupt delivery.
#ifndef LAB_CLOCK_H
#define LAB_CLOCK_H
#include "../interrupts/vectors.h"
#include "../interrupts/intx_source.h"
#include "timer.h"
#include "../cpu/page.h"
typedef struct __attribute__((packed)){UINT16 limit;UINT64 base;} TablePtr;
static UINT32 bsp_vectors[256][4] __attribute__((aligned(16)));
extern void intx_vector(void),usb_second_vector(void),usb_shared_vector(void);
volatile UINT32 usb_notices[3];
extern UINT8 module_vectors[][16];
volatile UINT32 module_pending;
static TablePtr native_table,firmware_table;
volatile UINT32 device_pending;
// The BSP vector tests these two bytes together. Only the low byte
// describes idle state to device handlers.
volatile struct {uint8_t wait,callback;} irq_scope __attribute__((aligned(2)));
volatile UINT64 irq_stamp,irq_sequence;
static uint8_t irq_wait_mode=IRQ_IDLE;
volatile UINT64 foreground_irqs;
static UINT64 idle_waits,idle_ticks,probe_waits;
extern void gpu_vector(void),worker_vector(void),wifi_vector(void),audio_vector(void),usb_vector(void),nv_vector(void),clock_vector(void),ether_vector(void),other_vector(void),spurious_vector(void);
volatile UINT64 gpu_irqs,worker_irqs,wifi_irqs,audio_irqs,usb_irqs,nv_irqs,clock_irqs,ether_irqs,other_irqs;
static int clock_ready,tsc_mode;
static UINT32 lapic_hz;
static UINT32 apic_read(unsigned reg){
    return wide_apic?(UINT32)cpu_counter(0x800+reg/16):local_apic[reg/4];
}
static inline void local_write(unsigned x2,unsigned reg,UINT32 val){
    if(x2)__asm__ volatile("wrmsr"::"c"(0x800+reg/16),"a"(val),"d"(0):"memory");
    else local_apic[reg/4]=val;
}
static void apic_write(unsigned reg,UINT32 val){
    local_write(wide_apic,reg,val);
}
static void set_gate(UINT32 *gate,UINT16 cs,UINT64 addr){
    gate[0]=(UINT32)cs<<16|(UINT16)addr;
    gate[1]=((UINT32)addr&0xffff0000u)|0x8e00;
    gate[2]=(UINT32)(addr>>32);gate[3]=0;
}
static void bsp_gate(unsigned i,UINT16 cs,void (*fn)(void)){
    set_gate(bsp_vectors[i],cs,(UINTN)fn);
}
static inline void clock_deadline(UINT64 when){
    __asm__ volatile("wrmsr"::"c"(0x6e0u),"a"((UINT32)when),"d"((UINT32)(when>>32)):"memory");
}
#include "alarm.h"
_Static_assert(offsetof(TimerQueue,direct)==TIMER_DIRECT_COUNT,"clock vector queue offset");
// The vector has saved volatile GPRs. Countdowns must use a fresh clock
// after callbacks, while an absolute compare needs only the next deadline.
TIMER_IRQ_FN void clock_direct(void){
    UINT64 now=irq_scope.callback?irq_stamp:ordered_time();
    NativeTimer *next=queue_irq(&timers,now);
    if(next){
        UINT64 when=next->due;
        now=ticks();
        if(tick_before(now,when))clock_until(now,when);
    }
}
static int interrupts_enabled(void){
    UINT64 flags;
    __asm__ volatile("pushfq;popq %0":"=r"(flags)::"memory");
    return !!(flags&512);
}
// UEFI 2.11 section 2.3.4 allows the caller's IF after ExitBootServices.
// Keep Native's IDT installed. IRQ stubs only acknowledge and latch work,
// so they can interrupt firmware without re-entering a runtime service.
static inline int firmware_enter(void){return interrupts_enabled();}
static inline void firmware_leave(int enabled){
    if(enabled==interrupts_enabled())return;
    if(enabled)__asm__ volatile("sti":::"memory");
    else __asm__ volatile("cli":::"memory");
}
// Core 0 stays awake. Only the foreground owns the timer queue and APIC
// programming. While idle, observe the two IRQ notifications in RAM.
// The boot probe must verify timer delivery before entering this path.
static UINT64 clock_wait(UINT64 start,UINT64 delay){
    UINT64 elapsed=0;
    __asm__ volatile("cli":::"memory");
    if(device_pending)goto out;
    UINT64 when=start+delay;
    if(!clock_prepare_wait(&when))goto out;
    UINT64 entered=ordered_time();
    if(tick_before(entered,when)){
        UINT64 before=clock_irqs;
        irq_scope.wait=irq_wait_mode;
        __asm__ volatile("sti":::"memory");
        while(!device_pending&&clock_irqs==before)__asm__ volatile("pause");
        __asm__ volatile("cli":::"memory");
        UINT64 resumed=ordered_time();
        elapsed=resumed-entered;
        // A device IRQ alone cannot complete a timer measurement.
        if(__builtin_expect(irq_scope.wait==IRQ_STAMPED,0)){
            store_gap(&timed_sample.late,resumed-irq_stamp);
            if(timed_sample.late.count==GAP_SAMPLES)irq_wait_mode=IRQ_IDLE;
        }
        irq_scope.wait=0;
    }
    // Restore the queue alarm after borrowing the timer for a device.
    if(!tsc_mode||!timers.head||timers.head->due!=when)timer_rearm();
out:
    // Clear the latch before STI. A later IRQ belongs to the next turn.
    device_pending=0;
    __asm__ volatile("sti":::"memory");
    return elapsed;
}
static int clock_delivered(void *ctx){
    (void)ctx;
    return clock_irqs!=0;
}
static UINT64 calibration_start;
static void clock_proof(void){
    apic_write(0x320,VECTOR_CLOCK|(tsc_mode?0x40000:0));
    fence();
    __asm__ volatile("lidt %0"::"m"(native_table):"memory");
    UINT64 start=ordered_time();
    clock_until(start,start+ticks_us(10));
    __asm__ volatile("sti":::"memory");
}
// Core 0 needs its own one-shot timer even if this board has no eligible APs or
// frequency controls. Overlap the first alarm or calibration with display
// and device discovery. IF stays clear until the Native IDT is installed.
static void clock_begin(void){
    CpuId cpu=cpu_leaf(1,0);
    if((cpu.d&0x220)!=0x220)return; // MSR and local APIC
    UINT64 base=cpu_counter(0x1b);
    if((base&0x900)!=0x900||(base&~0xfffULL)!=0xfee00000)return;
    wide_apic=(base>>10)&1;
    local_apic=(volatile UINT32 *)(UINTN)0xfee00000;
    TablePtr old; UINT16 cs;
    __asm__ volatile("sidt %0;mov %%cs,%1":"=m"(old),"=r"(cs));
    if(!cs||!old.base||old.limit<511)return;
    cp((UINT8 *)bsp_vectors,(UINT8 *)(UINTN)old.base,512);
    for(unsigned i=32;i<256;i++)bsp_gate(i,cs,other_vector);
    for(unsigned i=0;i<MODULE_VECTORS;i++)
        set_gate(bsp_vectors[VECTOR_MODULE+i],cs,(UINTN)module_vectors[i]);
    bsp_gate(VECTOR_CLOCK,cs,clock_vector);
    bsp_gate(VECTOR_WORKER,cs,worker_vector);
    bsp_gate(VECTOR_WIFI,cs,wifi_vector);
    bsp_gate(VECTOR_INTX,cs,intx_vector);
    bsp_gate(VECTOR_GPU,cs,gpu_vector);
    bsp_gate(VECTOR_AUDIO,cs,audio_vector);
    bsp_gate(VECTOR_USB,cs,usb_vector);
    bsp_gate(VECTOR_USB_SECOND,cs,usb_second_vector);
    bsp_gate(VECTOR_USB_SHARED,cs,usb_shared_vector);
    bsp_gate(VECTOR_NV,cs,nv_vector);
    bsp_gate(VECTOR_ETHER,cs,ether_vector);
    bsp_gate(VECTOR_SPURIOUS,cs,spurious_vector);
    native_table=(TablePtr){sizeof(bsp_vectors)-1,(UINTN)bsp_vectors};
    // Keep legacy IRQs below this CPU's task priority. The only programmed
    // sources above it are the local timer, NIC, NVMe, Wi-Fi, GPU, HD Audio and xHCI.
    apic_write(0x80,0xd0);
    apic_write(0xf0,(apic_read(0xf0)&~255u)|0x100|VECTOR_SPURIOUS);
    tsc_mode=!!(cpu.c&(1u<<24));
    apic_write(0x320,0x10000|VECTOR_CLOCK);
    apic_write(0x380,0);
    firmware_table=old;
    if(tsc_mode)clock_proof();
    else{
        apic_write(0x3e0,3); // divide by 16
        calibration_start=ordered_time();
        apic_write(0x380,0xffffffff);
    }
}
static void clock_prepare(void){
    if(!native_table.base)return;
    if(!tsc_mode){
        UINT64 n=0xffffffffu-apic_read(0x390);
        UINT64 dt=ordered_time()-calibration_start;
        apic_write(0x380,0);
        if(!dt||n<100||n>UINT64_MAX/TSC_MAX_HZ)return;
        UINT64 rate=n*hz/dt;
        if(!rate||rate>1000000000u)return;
        lapic_hz=(UINT32)rate;
        clock_proof();
    }
    // An IRQ-only wait requires proof. On a deadline CPU the probe normally
    // arrived during the first frame, so no extra clock read is needed.
    if(!clock_irqs)io_probe(clock_delivered,NULL,NULL,ticks()+ticks_ms(100),hz);
    clock_disarm();
    if(!clock_irqs){
        __asm__ volatile("cli;lidt %0"::"m"(firmware_table):"memory");
        return;
    }
    // A packet or redraw on the 3050 spanned up to 7340 ns of a wake.
    // Reserve enough room before a deadline, never advance the alarm.
    turn_budget=ticks_ns(8000);
    clock_ready=1;
}
// Each AP runs this once on its own stack in long mode. Interrupt stubs
// stay inside the SIPI page so RIP addresses its private counters.
static unsigned worker_enter(UINT8 *page){
    simd_setup((Simd *)(page+JOB_SIMD));
    *(UINT32 *)(page+AP_POLICY)=performance_kind();
    UINT32 (*gates)[4]=(void *)(UINTN)*(UINT64 *)(page+AP_STACK);
    _Static_assert(sizeof bsp_vectors==4096,"one page per IDT");
    zero((UINT8 *)gates,32*16);
    for(unsigned j=32;j<256;j++)set_gate(gates[j],24,(UINTN)page+AP_EOI_STUB);
    set_gate(gates[VECTOR_CLOCK],24,(UINTN)page+AP_CLOCK_STUB);
    set_gate(gates[VECTOR_QUEUE],24,(UINTN)page+AP_QUEUE_STUB);
    extern void worker_timer_irq(uint8_t *);
    *(UINT64 *)(page+AP_TIMER_FN)=(UINTN)worker_timer_irq;
    *(UINT64 *)(page+AP_INTX_FN)=(UINTN)intx_dispatch;
    set_gate(gates[VECTOR_INTX],24,(UINTN)page+AP_INTX_STUB);
    set_gate(gates[VECTOR_SPURIOUS],24,(UINTN)page+AP_SPURIOUS_STUB);
    TablePtr idtr={sizeof bsp_vectors-1,(UINTN)gates};
    __asm__ volatile("lidt %0"::"m"(idtr):"memory");
    unsigned x2=cpu_counter(0x1b)&0x400;
    *(UINT32 *)(page+AP_X2APIC)=x2;
    local_write(x2,0x80,0xd0);
    local_write(x2,0xf0,0x100|VECTOR_SPURIOUS);
    local_write(x2,0x3e0,3);
    local_write(x2,0x320,VECTOR_CLOCK|(tsc_mode?0x40000:0));
    fence();
    if(tsc_mode)clock_deadline(ticks()+(hz>>10));
    else local_write(x2,0x380,lapic_hz>>10);
    __asm__ volatile("sti":::"memory");
    if(!(cpu_leaf(1,0).c&8))return UINT32_MAX;
    CpuId monitor=cpu_leaf(5,0);
    if((monitor.a&65535)<AP_MONITOR_BYTES)return UINT32_MAX;
    return (monitor.d&0xf000)?0x20:0;
}
#endif
