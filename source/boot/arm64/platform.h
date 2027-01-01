#pragma once
#include "board.h"
#include "drivers/storage/sd/platform.h"
#include "../../display/frame.h"
#include "layout.h"
#include "core/cpu/topology.h"
extern CpuTopology cpu_topology;
#include "core/cpu/arm64.h"
_Static_assert(ARM_CPUS>0&&ARM_CPUS<=32,"ARM boot CPU mask");
typedef struct {
    Display display;
    uint64_t ram;
    BoardStorage storage;
} ArmBoard;
typedef struct {
    const char *name,*driver;
    uintptr_t base;
    unsigned cls,irq,id;
    uint16_t bdf,parent; // PCI function and one-based bridge slot, independent of MMIO.
} ArmDevice;
enum { IO_BASE=ARM_DMA_BASE,IO_END=ARM_DMA_END,IO_PAGES=(IO_END-IO_BASE)/4096 };
static inline int arm_dma_window(const void *p,uint64_t bytes){
    uintptr_t a=(uintptr_t)p;
    return a>=IO_BASE&&a<IO_END&&bytes<=IO_END-a;
}
// Board drivers in a separate translation unit use the same DMA admission.
void *arm_dma_pages(uint32_t key,unsigned count);
void arm_dma_free(void *p);
extern unsigned arm_count;
extern ArmDevice arm_device[ARM_DEVICES];
unsigned arm_temperature(void);
unsigned arm_clock(unsigned);
// Optional boot probes return their timeout in milliseconds, or zero if idle.
unsigned arm_probe_start(void);
int arm_probe_done(int timeout);
extern volatile unsigned foreground_irqs;
void arm_desktop(const ArmBoard *);
void arm_key(unsigned,unsigned);
void arm_hid_changed(void);
void arm_display_changed(void);
void arm_keys(const unsigned char report[8]);
void arm_pointer(int,int,int,int);
void arm_network(unsigned phase,uint32_t ip,unsigned mbps);
void arm_log(const char *);
uint64_t arm_io_deadline(uint64_t now);
uint64_t arm_ms(void);
void arm_events(void);
unsigned arm_address(void);
const char *arm_link_name(void);
int arm_transport(int working,int completed);
void arm_ssh_status(unsigned state);
static inline void arm_alarm(uint64_t deadline){
    __asm__ volatile("msr cntp_cval_el0,%0; msr cntp_ctl_el0,%1; isb"
                     ::"r"(deadline),"r"(1UL):"memory");
}
void arm_timer_irq(void);
uint64_t arm_wait(void);
// All ARM deadlines use the physical counter. Only uptime needs an epoch.
static inline uint64_t arm_ticks(void){
    uint64_t t;
    __asm__ volatile("isb; mrs %0,cntpct_el0":"=r"(t));
    return t;
}
extern uint64_t hz;
typedef struct {uint64_t samples,busy;unsigned job,value;} ArmStats;
int arm_worker_stats(unsigned id,ArmStats *s);
int arm_work(unsigned id,unsigned op);
const char *arm_power(int);
