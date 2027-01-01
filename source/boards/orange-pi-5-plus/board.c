#include "../../boot/arm64/platform.h"
#include "../../boot/arm64/start.h"
#include "tree.h"
#include "drivers/gpu/simplefb.h"
#include "devices.h"

static RkBoard hw;
#include "drivers/board/gicv3.h"
#include "drivers/board/psci.h"
#include "drivers/board/rk3588.h"
#include "drivers/gpu/rk3588_hdmi.h"
#include "drivers/board/rk3588_thermal.h"
#include "drivers/gpu/rk3588_vop.h"
#include "../../boot/arm64/workers.h"
#ifdef ARM_VIRT_TEST
static unsigned timer_seen,usb_seen_irq;
#include "virt.h"
#define ARM_SERIAL_STATUS virt_status
#else
#include "drivers/storage/nvme/platform.h"
#include "drivers/pci/rk3588.h"
#endif
static inline int board_irq_ready(void){return 1;}
static inline int board_pending(void){return thermal.pending;}
static inline uint64_t board_deadline(uint64_t due){return hdmi_due&&hdmi_due<due?hdmi_due:due;}
static inline void board_dispatch(void){
    if(thermal.pending)thermal_dispatch();
    if(hdmi_due)hdmi_dispatch();
}
#include "../../boot/arm64/events.h"
#include "drivers/board/dw_uart.h"

#include "drivers/usb/xhci/dwc3.h"
#include "drivers/pci/arm_nvme.h"
void arm_irq(void){
    unsigned id=gic_ack();
    if(id>=1020)return;
    foreground_irqs++;
#ifdef ARM_VIRT_TEST
    if(id==30)timer_seen=1;
    if(id==36)usb_seen_irq=1;
#endif
    if(id==30)__asm__ volatile("msr cntp_ctl_el0,xzr; isb":::"memory");
    else if(id==hw.irq)uart_irq();
    else if(!arm_nvme_irq(id)&&!hdmi_irq(id)&&!thermal_irq(id))for(unsigned i=0;i<host_count;i++){
        if(id!=arm_device[host_first+i].irq)continue;
        volatile uint32_t *reg=usb_iman[i];
        if(reg&&(*reg&1)){*reg=3;arm_xirq();}
        break;
    }
    gic_done(id);
}
unsigned arm_clock(unsigned seconds){return seconds%86400;}
static void board_start(const void *dt){
    if(!rk_discover(dt,&hw))return;
#ifdef ARM_VIRT_TEST
    uart_start();
    virt_pci(1,0x0c0330,0x10000000);
    arm_log("NativeOS ARM64 virt test\n");
#else
    arm_log("NativeOS " BOARD_MODEL " ARM64\n");
#endif
    char disk_id[16];
    unsigned workspace=tree_workspace(dt,disk_id);
    hw.fb=simplefb(dt);
    device("Interrupt controller",hw.gic,0x080000,0,"GICv3");
    device("Serial console",hw.uart,0x070000,hw.irq,"UART");
    rk_resources(dt);
    hdmi_discover(dt);
    vop_discover(dt);
    inventory(dt);
    usb_hosts(dt);
    memory();
    if(!gic_start()||!gic_route(hw.irq,1)){arm_log("GIC unavailable\n");return;}
    uart_start();
    arm_nvme_discover(dt,workspace==3);
    thermal_start(dt);
    hdmi_start();
    unsigned mask=start_cores();
    if(hw.fb.pixels)device("Framebuffer",(uintptr_t)hw.fb.pixels,0x030000,0,"SimpleFB");
    __asm__ volatile("dsb sy; msr daifclr,#2; isb":::"memory");
    ArmBoard board={hw.fb,hw.ram,mask,{workspace,disk_id}};
    arm_desktop(&board);
}
