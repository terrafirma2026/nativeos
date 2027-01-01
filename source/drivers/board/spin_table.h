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
