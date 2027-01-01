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
// The second test slot carries either another xHCI or NVMe.
static unsigned virt_hosts;
static void virt_usb(void){
    for(unsigned i=0;i<2;i++)
        if(virt_pci(i+1,0x0c0330,0x10000000+i*0x1000000))virt_hosts|=1u<<i;
}
static int host_ready(const void *dt,int n,uintptr_t base,unsigned irq){
    return irq>=36&&irq<=37&&(virt_hosts&(1u<<(irq-36)))&&
           base==0x10000000+(irq-36)*0x1000000&&match(dt,n,"dr_mode","host");
}
// PCI slot 3 routes to SPI 6. Its class selects OHCI or SDHCI.
static void usb2_discover(const void *dt){
    (void)dt;
    // QEMU usb-ehci uses INTD. Derive the swizzled line from PCI config.
    if(virt_pci(5,0x0c0320,0x14000000)){
        unsigned pin=(read32(0x3f000000+5*0x8000+0x3c)>>8)&255;
        if(pin>=1&&pin<=4){
            unsigned irq=35+((5+pin-1)&3);
            ehci_bus[ehci_count++]=(Usb2Bus){0x14000000,arm_count,irq};
            device("USB EHCI",0x14000000,0x0c0320,irq,NULL);
        }
    }
    if(virt_pci(3,0x0c0310,0x12000000)){
        ohci_bus[ohci_count++]=(Usb2Bus){0x12000000,arm_count,38};
        device("USB OHCI",0x12000000,0x0c0310,38,NULL);
    }
}
// The virtual board has SDHCI for both slots. RK3588 uses DesignWare
// for the socket. Both expose the same installer and volume binding.
static void virt_cards(unsigned workspace){
    if(virt_pci(3,0x080501,0x12000000))
        card_register((CardHost){.base=0x12000000,.irq=38,.kind=CARD_EMMC},workspace);
    if(virt_pci(4,0x080501,0x13000000))
        card_register((CardHost){.base=0x13000000,.irq=35,.kind=CARD_SDHC},workspace);
}
#include "drivers/storage/nvme/pci.h"
static uintptr_t pci_nvme_endpoint(const void *dt,int selected,ArmNvme *out){
    uintptr_t cfg=0x3f000000+2*0x8000;
    uint32_t id,base=0;
    if(!pci_identify(cfg,&nvme_pci,&id))return 0;
    if(selected){
        uint32_t cmd=read32(cfg+4);
        if(!pci_inta(cfg,cmd))return 0;
        // Firmware allocates across virt's low MMIO aperture. A direct
        // QEMU boot leaves slot 2 unassigned, between xHCI and SDHCI.
        PciRange range=(cmd&2)?(PciRange){0x10000000,0x3efeffff}:
                              (PciRange){0x11000000,0x11ffffff};
        base=pci_claim(cfg,cmd,&nvme_pci,range);
        if(!base)return 0;
    }
    *out=(ArmNvme){base,id,37,arm_count,2<<3,0};
    return selected?base:cfg;
}
static void pci_nvme_unmask(void){}
static void virt_status(void){
    char state[]="CPU 0------- timer 0 usb 0\n";
    for(unsigned i=1;i<cpu_topology.count;i++){
        ArmStats s;
        if(!arm_worker_stats(i,&s))continue;
        state[4+i]=s.samples?'0'+i:'+';
        if(!s.samples&&!s.job)arm_work(i,JOB_BENCH);
    }
    state[19]=timer_seen?'1':'0';
    state[25]='0'+usb_seen_irq;
    arm_log(state);
    arm_log("MIDR");
    for(unsigned id=0;id<ARM_CPUS;id++){
        arm_log(" ");arm_log(arm_cpu_model(id));
        if(arm_cpu[id].boot_mhz)arm_log(" unexpected clock");
    }
    arm_log("\n");
    if(usb_seen_irq&8)arm_log("EHCI interrupt received\n");
    if(nv_irqs)arm_log("NVMe interrupt received\n");
}
