extern void arm_secondary(void);
static void workers_start(void){
    if(!hw.gic||!hw.cpu)return;
    for(unsigned i=1;i<ARM_CPUS;i++){
        uintptr_t *slot=(uintptr_t *)hw.release[i];
        if(!slot||__atomic_load_n(slot,__ATOMIC_RELAXED))continue;
        __atomic_store_n(slot,(uintptr_t)arm_secondary,__ATOMIC_RELEASE);
        __asm__ volatile("dc cvac,%0"::"r"(slot):"memory");
    }
    __asm__ volatile("dsb sy; sev":::"memory");
}

static inline void worker_signal(unsigned target){
    __asm__ volatile("dsb ishst":::"memory");
    write32(hw.gic+0xf00,(target<<16)|1);
}
static inline unsigned worker_target(void){
    write32(hw.cpu+4,255);write32(hw.cpu,1);
    __asm__ volatile("dsb sy; isb":::"memory");
    return read32(hw.gic+0x800)&255;
}
// SGI 1 is the only interrupt routed to a worker. Keep IRQs masked and
// consume its acknowledge token here, so a wake just before WFI stays pending.
static inline int worker_wake(void){
    __asm__ volatile("dsb sy; wfi":::"memory");
    unsigned ack=read32(hw.cpu+12);
    if((ack&1023)>=1020)return 0;
    write32(hw.cpu+16,ack);
    return (ack&1023)==1;
}
#include "../../boot/arm64/workers.h"
