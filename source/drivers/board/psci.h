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
static unsigned start_cores(void){
    unsigned mask=1;
    for(unsigned i=1;i<ARM_CPUS;i++){
        if(!(hw.cpus&(1u<<i)))continue;
        if(!psci(0xc4000003,board_mpidr(i),(uintptr_t)arm_secondary))mask|=1u<<i;
    }
    return mask;
}
