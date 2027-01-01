// PSCI 0.2 and newer. The device tree supplies the firmware conduit.
static int arm_smccc(unsigned fn,uint64_t a,uint64_t b,uint32_t *word){
    register uint64_t x0 __asm__("x0")=fn,x1 __asm__("x1")=a,x2 __asm__("x2")=b,x3 __asm__("x3")=0;
    if(!hw.psci)return -1;
    if(hw.psci==1)
        __asm__ volatile("smc #0":"+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3)::"memory","cc");
    else
        __asm__ volatile("hvc #0":"+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3)::"memory","cc");
    if(word&&!(int)x0)*word=(uint32_t)x3;
    return (int)x0;
}
static int psci(unsigned fn,uint64_t a,uint64_t b){
    return arm_smccc(fn,a,b,NULL);
}
const char *arm_power(int off){
    psci(off?0x84000008:0x84000009,0,0);
    return "Firmware power control unavailable";
}
extern void arm_secondary(void);
static void start_cores(void){
    // A failed start leaves the discovered CPU offline in its original slot.
    __asm__ volatile("dsb ishst":::"memory");
    for(unsigned i=1;i<cpu_topology.count;i++)
        psci(0xc4000003,cpu_topology.location[i].hardware_id,(uintptr_t)arm_secondary);
}
