#pragma once
// Capture identity once on each running CPU. The clock belongs to the
// firmware handoff, independent of the architectural counter frequency.
typedef struct {
    uint32_t midr,boot_mhz;
} ArmCpuInfo;
extern ArmCpuInfo arm_cpu[ARM_CPUS];
static inline void arm_identify(unsigned id){
    uint64_t value;
    __asm__ volatile("mrs %0,midr_el1":"=r"(value));
    __atomic_store_n(&arm_cpu[id].midr,(uint32_t)value,__ATOMIC_RELEASE);
}
static inline const char *arm_cpu_model(unsigned id){
    unsigned midr=__atomic_load_n(&arm_cpu[id].midr,__ATOMIC_ACQUIRE);
    if(!midr)return "Unavailable";
    if((midr>>24)==0x41)switch((midr>>4)&4095){
    case 0xd03:return "Cortex-A53";
    case 0xd05:return "Cortex-A55";
    case 0xd07:return "Cortex-A57";
    case 0xd08:return "Cortex-A72";
    case 0xd0b:return "Cortex-A76";
    }
    return "ARM64";
}
