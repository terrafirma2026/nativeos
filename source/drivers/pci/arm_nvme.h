// Inventory the firmware endpoint even on Live. Only the selected boot
// transport may reset the controller, submit DMA or claim the interrupt.
#include "drivers/storage/nvme/platform.h"
#include "core/interrupts/wake.h"
ArmNvme board_nvme;
volatile uint64_t nv_irqs;
static void arm_nvme_discover(const void *dt,int selected){
    if(arm_count==ARM_DEVICES)return;
    ArmNvme endpoint;
    uintptr_t address=pci_nvme_endpoint(dt,selected,&endpoint);
    if(!address)return;
    device("NVMe",address,0x010802,endpoint.irq,NULL);
    ArmDevice *d=arm_device+endpoint.slot;
    d->id=endpoint.id;d->bdf=endpoint.bdf;d->parent=endpoint.parent;
    if(selected)board_nvme=endpoint;
    arm_log("NVMe controller detected\n");
}
static int arm_nvme_irq(unsigned id){
    if(id!=board_nvme.irq||!board_nvme.mmio)return 0;
    // Level interrupt. The consumer unmasks only after draining the CQ.
    write32(board_nvme.mmio+0x0c,1);
    nv_irqs++;
    io_post(WAKE_STORAGE);
    return 1;
}
int board_nvme_start(void){
    if(!gic_route(board_nvme.irq,1))return 0;
    pci_nvme_unmask();
    return 1;
}
