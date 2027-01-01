// RK3588 Mali-G610. The firmware description is sufficient for inventory,
// but only a live bus and the hardware ID can establish a working device.
#include "mali_csf.h"
static MaliCsf mali;
static unsigned mali_slot;
static const char *mali_access(void){
    if(!mali.base)return "unavailable";
    if(!rk_powered(RK_GPU))return "power unavailable";
    if(!rk_clocks(66,0x7fda)||(read32(rk.cru+0xb08)&0x5f30))return "clocks or reset";
    return NULL;
}
static void mali_discover(const void *dt){
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-mali");
    if(!enabled_node(dt,n)||arm_count>=ARM_DEVICES)return;
    uintptr_t b=reg_address(dt,n,0);
    unsigned irq=named_spi(dt,n,"gpu"),mmu=named_spi(dt,n,"mmu");
    mali_slot=arm_count;
    device("Mali-G610",b,0x030200,irq,NULL);
    unsigned job=named_spi(dt,n,"job");
    const fdt32_t *c=dt_cells(dt,n,"clocks",6);
    if(!rk_window(dt,n,0,0xfb000000,0x200000)||!rk_domain(dt,n,RK_GPU)||
       fdt_node_check_compatible(dt,n,"arm,mali-valhall-csf")||!c||
       job!=124||mmu!=125||irq!=126)return;
    static const char *const names[]={"core","coregroup","stacks"};
    for(unsigned i=0;i<3;i++){
        int j=fdt_stringlist_search(dt,n,"clock-names",names[i]);
        if(j<0||j>=3||!rk_clock_source(c[2*j])||fdt32_to_cpu(c[2*j+1])!=262+i)return;
    }
    mali.base=b;mali.irq=irq;mali.mmu_irq=mmu;mali.job_irq=job;
}
static const char *mali_probe(void){
    const char *reason=mali_access();
    if(!reason&&mali.phase==MALI_FENCED)reason=mali.result;
    if(!reason&&!mali_identify(&mali))reason="unexpected GPU properties";
    if(mali.base)arm_device[mali_slot].driver=reason?NULL:"Mali CSF control";
    return reason;
}
const char *board_csf_start(const uint8_t *data,unsigned size,int job){
    if(mali.due)return "in progress";
    if(!data||!size)return "CSF image unavailable";
    const char *reason=mali_probe();
    if(reason)return reason;
    const char *result=mali_begin(&mali,mali_slot,data,size,job);
    if(!mali.due&&mali.phase!=MALI_FENCED)mali_fw_drop(&mali.fw);
    return result;
}
#include "mali_frame.h"
static int mali_irq(unsigned id){
    if(!mali.due||(id!=mali.irq&&id!=mali.mmu_irq&&(!mali.fw.vm.root||id!=mali.job_irq)))return 0;
    if(!mali_access())return mali_interrupt(&mali,id);
    if(mali.fw.vm.root)gic_mask(mali.job_irq);
    gic_mask(mali.irq);
    gic_mask(mali.mmu_irq);
    mali.event=MALI_FAULT;
    return 1;
}
static void mali_service(void){
    if(!mali.event&&(mali.due==UINT64_MAX||arm_ticks()<mali.due))return;
    if(mali_access()){
        mali_unroute(&mali);
        mali.due=mali.event=0;
        mali.phase=MALI_FENCED;
        mali_frames=mali_frames==2?-1:0;
        mali.result="power lost";
        arm_device[mali_slot].driver=NULL;
        return;
    }
    mali_step(&mali);
    if(mali.phase==MALI_FENCED)arm_device[mali_slot].driver=NULL;
}
