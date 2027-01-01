// QEMU virt highmem=off. Slots 1–4 route xHCI, NVMe and two SDHCI hosts to SPI 4/5/6/3.
#include "drivers/storage/nvme/platform.h"
static uint32_t virt_pci(unsigned slot,unsigned cls,uint32_t bar){
    uintptr_t cfg=0x3f000000+slot*0x8000;
    if((read32(cfg+8)>>8)!=cls)return 0;
    write32(cfg+16,bar);
    write32(cfg+20,0);
    *(volatile uint16_t *)(cfg+4)=6;
    return read32(cfg);
}
// The virtual board has SDHCI for both slots. RK3588 uses DesignWare
// for the socket. Both expose the same installer and volume binding.
static void virt_cards(unsigned workspace){
    if(virt_pci(3,0x080501,0x12000000))
        card_register((CardHost){.base=0x12000000,.irq=38,.kind=CARD_EMMC},workspace);
    if(virt_pci(4,0x080501,0x13000000))
        card_register((CardHost){.base=0x13000000,.irq=35,.kind=CARD_SDHC},workspace);
}
static int pci_nvme_endpoint(const void *dt,ArmNvme *out){
    unsigned id=virt_pci(2,0x010802,0x11000000);
    if(!id)return 0;
    *out=(ArmNvme){0x11000000,id,37,arm_count};
    return 1;
}
static void pci_nvme_unmask(void){}
static void virt_status(void){
    char state[]="CPU 0------- timer 0 usb 0\n";
    for(unsigned i=1;i<ARM_CPUS;i++){
        ArmStats s;
        if(!arm_worker_stats(i,&s))continue;
        state[4+i]=s.samples?'0'+i:'+';
        if(!s.samples&&!s.job)arm_work(i,JOB_BENCH);
    }
    state[19]=timer_seen?'1':'0';
    state[25]=usb_seen_irq?'1':'0';
    arm_log(state);
    if(nv_irqs)arm_log("NVMe interrupt received\n");
}
