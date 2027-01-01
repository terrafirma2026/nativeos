// Each worker has a separate page-aligned SIPI vector and job queue.
#include "worker.h"
#include "simd.h"
#ifndef LAB_SPEED_H
#define LAB_SPEED_H
extern const UINT8 speed_start[],speed_end[];
#include "topology.h"
static CpuTopology cpu_topology;
static unsigned worker_count;
static volatile UINT32 *speed_pages[CPU_LIMIT-1];
static UINT64 workers_online;
static int worker_online(unsigned k){
    return k<CPU_LIMIT&&(workers_online>>k&1);
}
static int workers_complete(void){
    return worker_count+1==cpu_topology.count&&workers_online==(((1ULL<<worker_count)-1)<<1);
}
int wide_apic; // Also read by the boot CPU's assembly EOI path.
static Simd boot_simd;
static unsigned speed_sequence;
static volatile UINT32 *local_apic;

static int worker_page(UINT32 addr){
    UINTN size=(UINTN)speed_end-(UINTN)speed_start;
    if(size<=AP_ENTRY64||size>AP_CODE_LIMIT||worker_count+1>=cpu_topology.count)return 0;
    unsigned i=worker_count;
    UINT8 *page=(UINT8 *)(UINTN)addr;
    zero(page,4096);cp(page,speed_start,size);
    cp(page+JOB_CLOCK,(UINT8 *)&hz,8);
    UINT32 table=addr+AP_GDT,entry=addr+AP_ENTRY32;
    cp(page+AP_GDTR+2,(UINT8 *)&table,4);
    cp(page+AP_FAR32,(UINT8 *)&entry,4);
    page[AP_EXPECTED_ID]=cpu_topology.location[i+1].hardware_id;
    speed_pages[worker_count++]=(volatile UINT32 *)(UINTN)addr;
    return 1;
}
static int speed_icr_idle(void){
    if(wide_apic)return 1;
    return io_register(local_apic+0x300/4,4,4096,0,ticks_ms(10),ticks_us(20));
}
static void speed_deliver(UINT32 dest,UINT32 vector){
    if(wide_apic){
        __asm__ volatile("mfence;lfence;wrmsr"::"c"(0x830),"a"(vector),"d"(dest):"memory");
    }else{
        fence();
        if(!(vector&(3u<<18)))local_apic[0x310/4]=dest<<24;
        local_apic[0x300/4]=vector;
    }
}
static int speed_ipi(UINT32 dest,UINT32 vector){
    if(dest>=255||dest==cpu_topology.location[0].hardware_id||!speed_icr_idle())return 0;
    speed_deliver(dest,vector);
    return speed_icr_idle();
}
#include "mailbox.h"
// Each target gets a private vector. Share the two settling intervals
// across the group so they do not grow with the processor count.
static void workers_start(unsigned mode){
    UINT32 word=(++speed_sequence<<8)|(mode?31:0);
    for(unsigned i=0;i<worker_count;i++){
        volatile UINT32 *p=speed_pages[i];
        p[AP_SPEED_MODE/4]=mode;
        if(speed_ipi(p[AP_EXPECTED_ID/4],0xc500))p[AP_SPEED/4]=word;
    }
    io_delay(ticks_ms(10));
    for(unsigned pass=0;pass<2;pass++){
        if(pass)io_delay(ticks_ms(1));
        for(unsigned i=0;i<worker_count;i++){
            volatile UINT32 *p=speed_pages[i];
            if(p[AP_SPEED/4]&&!p[AP_ACK/4])
                speed_ipi(p[AP_EXPECTED_ID/4],0x4600|((UINTN)p>>12));
        }
    }
}
static unsigned speed_confirmed(unsigned ratio){
    if(!performance_mode&&(ratio<8||ratio>31||(workers_online&&!speed_pages[0][AP_SPEED_MODE/4])))return 0;
    unsigned count=1;
    for(unsigned i=0;i<worker_count;i++){
        if(!worker_online(i+1))continue;
        volatile UINT32 *p=speed_pages[i];
        count+=worker_ack(p)&&p[AP_RATIO/4]==ratio;
    }
    return count;
}
#include "core/timers/clock.h"
#include "../memory/identity.h"
// A 32-bit SIPI stub needs a low root. Only mirror a high root for the
// transition. Every worker then uses the boot CPU's actual page tables.
static int worker_mapping(void){
    UINT64 root=identity_root;
    if(!root||root>=(1ULL<<47))return 0;
    for(unsigned i=0;i<worker_count;i++)
        if(!identity_code(root,(UINTN)speed_pages[i],4096))return 0;
    UINT64 low=root>>32?pages_get(1,1):root;
    if(!low)return 0;
    // Reserve each worker's three stack pages and a private IDT above
    // its stack. No interrupt tables are stored in the EFI for idle slots.
    enum { STACK_PAGES=3, WORKER_PAGES=STACK_PAGES+1 };
    UINT64 stacks=pages_get(worker_count*WORKER_PAGES,0);
    if(!stacks){if(low!=root)pages_put(low);return 0;}
    if(low!=root)cp((UINT8 *)(UINTN)low,(const UINT8 *)(UINTN)root,4096);
    UINT32 nx=cpu_counter(0xc0000080)&0x800,bsp=cpu_topology.location[0].hardware_id;
    for(unsigned i=0;i<worker_count;i++){
        volatile UINT32 *p=speed_pages[i];
        p[AP_PML4/4]=(UINT32)low;
        cp((UINT8 *)p+AP_ROOT,(UINT8 *)&root,8);
        p[AP_NX/4]=nx;
        p[AP_FAR64/4]=(UINT32)(UINTN)p+AP_ENTRY64;
        p[(AP_FAR64+4)/4]=24;
        UINT64 top=stacks+(WORKER_PAGES*i+STACK_PAGES)*4096;
        UINT64 entry=(UINTN)worker_enter,step=(UINTN)worker_step,request=(UINTN)speed_request;
        cp((UINT8 *)p+AP_STACK,(UINT8 *)&top,8);
        cp((UINT8 *)p+AP_ENTER,(UINT8 *)&entry,8);
        cp((UINT8 *)p+AP_STEP,(UINT8 *)&step,8);
        cp((UINT8 *)p+AP_REQUEST,(UINT8 *)&request,8);
        p[AP_BSP_ID/4]=bsp;
        p[AP_TIMER_MODE/4]=tsc_mode?2:1;
        p[AP_LAPIC_HZ/4]=lapic_hz;
    }
    return 1;
}
// AP timers can fire while the next sibling is starting. Check once
// collectively before handing any worker a timed job.
static int workers_ticking(void *ctx){
    (void)ctx;
    UINT64 ready=0;
    for(unsigned i=0;i<worker_count;i++){
        volatile UINT32 *p=speed_pages[i];
        if(worker_ack(p)&&p[AP_TIMER_COUNT/4])
            ready|=1ULL<<(i+1);
    }
    workers_online=ready;
    return workers_complete()?IO_DONE:IO_PENDING;
}
static __attribute__((cold)) void speed_init(int test){
    if(!clock_ready||!worker_count)return;
    int control=!test&&worker_count+1==cpu_topology.count&&cpu_topology.packages==1&&speed_allowed();
    if(!worker_mapping())return;
    workers_start(test?SPEED_MOCK:control);
    io_irq_probe(workers_ticking,NULL,NULL,&worker_irqs,WAKE_WORKER,ticks()+ticks_ms(100));
    if(!control||speed_confirmed(31)!=cpu_topology.count||!(cpu_leaf(6,0).a&128))return;
    // HWP is package scoped and remains enabled until reset. Only access
    // HWP capabilities after enabling and verifying IA32_PM_ENABLE.
    __asm__ volatile("wrmsr"::"c"(0x770),"a"(1),"d"(0):"memory");
    if(!(cpu_counter(0x770)&1))return;
    speed_caps=(UINT32)cpu_counter(0x771);
    for(unsigned i=0;i<worker_count;i++)speed_pages[i][AP_SPEED_MODE/4]=SPEED_HWP;
    UINT32 state[4]={0};
    apply_frequency(PLATFORM_FREQ_MAX,state);
}
#endif
