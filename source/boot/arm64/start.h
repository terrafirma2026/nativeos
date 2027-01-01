#include "memory.h"
#include "util.h"
ArmDevice arm_device[ARM_DEVICES];
ArmCpuInfo arm_cpu[ARM_CPUS];
unsigned arm_count;
static void device(const char *name,uintptr_t base,unsigned cls,unsigned irq,const char *driver){
    if(base&&arm_count<ARM_DEVICES)
        arm_device[arm_count++]=(ArmDevice){name,driver,base,cls,irq,0,0,0};
}

uint64_t hz;
static uint64_t start;
uint64_t arm_ms(void){return (arm_ticks()-start)*1000/hz;}

static __attribute__((cold,minsize)) void board_start(const void *tree);
void arm_main(const void *tree){
    __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
    start=arm_ticks();
    arm_identify(0);
    board_start(tree);
}
