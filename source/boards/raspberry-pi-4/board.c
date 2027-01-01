#include "../../boot/arm64/platform.h"
#include "dma.h"
#include "tree.h"
#include "../../boot/arm64/start.h"
unsigned pi_controller;
static PiDevices hw;
#include "drivers/board/pl011.h"
#include "drivers/board/arm_serial.h"
#include "drivers/board/gicv2.h"
#include "drivers/board/spin_table.h"
#include "../../boot/arm64/workers.h"
#include "drivers/board/bcm2711.h"
#include "drivers/board/gpio_bcm2711.h"
#include "drivers/board/entropy_rng200.h"
#include "drivers/gpu/videocore.h"
#include "drivers/pci/bcm2711.h"
static void inventory(const void *dt){
    if(hw.gpio){
        device("GPIO",hw.gpio,0x080000,0,"BCM2711 GPIO");
        if(hw.act_pin){
            pi_activity(0);gpio_function(hw.act_pin,1);
            arm_log("Activity LED ready\n");
        }
    }
    if(hw.rng){
        rng_start();
        device("Hardware random generator",hw.rng,0x088000,0,"RNG200");
    }
    device("Arm interrupt controller",hw.gic,0x080000,0,"GICv2");
    device("Serial console",hw.uart,0x070000,hw.uart_irq,"PL011");
    device("SoC temperature",hw.avs,0x118000,0,"AVS");
    if(arm_temperature())arm_log("Thermal sensor ready\n");
    device("VideoCore mailbox",hw.mbox,0x030000,0,"VideoCore");
    device("microSD",hw.sd,0x080500,hw.sd_irq,"SDHCI");
    pi_controller=arm_count;
    device("USB OTG",hw.usb,0x0c0380,hw.usb_irq,NULL);
    device("Broadcom GENET",hw.genet,0x020000,hw.genet_irq,NULL);
    int node=-1;
    while((node=fdt_node_offset_by_compatible(dt,node,"brcm,bcm2711-pcie"))>=0){
        if(enabled_node(dt,node))pi_pcie(dt,node,reg_address(dt,node,0));
    }
}
#include "header.h"
#include "drivers/usb/device/dwc2.h"
static int pi_ip_input(const uint8_t *,unsigned);
static void pi_link_lost(void);
#include "drivers/network/ethernet/genet.h"
#include "network.h"
#include "interrupts.h"
uintptr_t pi_sd_port(void){
    return hw.workspace==1&&hw.sd&&gic_route(hw.sd_irq,1)?hw.sd:0;
}
static void board_start(const void *tree){
    if(!pi_discover(tree,&hw))return;
    if(hw.uart){
        if(hw.gpio){gpio_function(14,4);gpio_function(15,4);}
        pl011_console(hw.uart);
    }
    arm_log("NativeOS Pi 4 ARM64\n");
    inventory(tree);
    memory();
    ArmBoard board={framebuffer(),hw.ram,hw.cpu_mask,{hw.workspace,hw.usb_id}};
    if(gic_start()){
        if(hw.uart&&gic_route(hw.uart_irq,1))uart_start();
        __asm__ volatile("dsb sy; msr daifclr,#2; isb":::"memory");
    }
    workers_start();
    usb_start();
    genet_start();
    arm_desktop(&board);
}
