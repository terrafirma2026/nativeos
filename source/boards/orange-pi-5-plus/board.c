#include "../../boot/arm64/platform.h"
#include "../../boot/arm64/start.h"
#include "tree.h"
#include "drivers/gpu/simplefb.h"

static RkBoard hw;
#include "drivers/board/gicv3.h"
#include "drivers/storage/sd/arm.h"
#include "drivers/board/psci.h"
#include "drivers/board/entropy_smccc.h"
#include "drivers/board/rk3588.h"
#include "drivers/board/entropy_rk3588.h"
#include "drivers/board/rk3588_cpu.h"
#include "drivers/board/rtc_hym8563.h"
#include "drivers/gpu/rk3588_hdmi.h"
#include "drivers/input/rk3588_ir.h"
#include "drivers/board/rk3588_led.h"
#include "drivers/audio/rk3588.h"
#include "drivers/board/rk3588_thermal.h"
#include "drivers/board/rk3588_saradc.h"
#include "services/reports/rk3588_sensors.h"
#include "drivers/gpu/rk3588_planes.h"
#include "drivers/gpu/rk3588_rga.h"
#include "drivers/gpu/rk3588_mali.h"
#include "services/reports/mali.h"
#include "../../boot/arm64/workers.h"
#ifdef ARM_VIRT_TEST
static unsigned timer_seen,usb_seen_irq;
#include "virt.h"
#define ARM_SERIAL_STATUS virt_status
#include "drivers/board/pl011.h"
#else
#include "drivers/storage/nvme/platform.h"
#include "drivers/board/dw_uart.h"
#include "drivers/pci/rk3588.h"
#include "drivers/storage/sd/rk3588.h"
#endif
#include "drivers/network/ethernet/rtl8125.h"
#include "drivers/usb/dwc3/discover.h"
#include "drivers/usb/dwc3/peripheral.h"
static inline int board_irq_ready(void){return 1;}
static inline int board_pending(void){return d3_pending()||hdmi_pending()||mali.event||rga.result||rtc_bus.result||thermal.pending||ir_pending()||audio_pending()||rtl_pending();}
static inline uint64_t board_deadline(uint64_t due){
    if(d3.due&&d3.due<due)due=d3.due;
    if(au.due&&au.due<due)due=au.due;
    if(sar.due&&sar.due<due)due=sar.due;
    if(sense_due&&sense_due<due)due=sense_due;
    if(mali.due&&mali.due<due)due=mali.due;
    return hdmi_deadline(arm_net_deadline(rtl_deadline(due)));
}
static inline int expired(uint64_t due,uint64_t now){return due&&due<=now;}
static inline void board_dispatch(void){
    // One time sample selects work. An IRQ always wins over a future deadline.
    uint64_t now=arm_ticks();
    if(d3_pending()||expired(d3.due,now))d3_service();
    if(ir_pending())ir_dispatch();
    rtl_step(now);
    if(thermal.pending)thermal_dispatch();
    if(mali.event||expired(mali.due,now)){
        mali_service();
        if(mali_frames!=2)arm_mali_wake();
    }
    if(expired(sar.due,now))sar_start();
    if(expired(sense_due,now))rk_sense_step();
    // Cable loss can cancel scanout and HDMI audio before debounce expires.
    int video=hdmi_pending()||hdmi_deadline(UINT64_MAX)<=now;
    if(video||(hdmi_due&&vop.due))hdmi_service();
    if(au.due&&(audio_pending()||au.due<=now||(audio_hdmi()&&(video||hdmi_due))))audio_step();
}
#include "drivers/board/arm_serial.h"

#include "drivers/pci/arm_nvme.h"
Usb2Bus ehci_bus[USB2_BUSES];
unsigned ehci_count;
Usb2Bus ohci_bus[USB2_BUSES];
unsigned ohci_count;
int usb2_route(unsigned irq,int on){return gic_route(irq,on);}
#ifndef ARM_VIRT_TEST
#include "drivers/usb/host/rk3588_usb2.h"
#endif
#ifdef ARM_VIRT_TEST
#define ARM_IRQ_TRACE virt_irq_trace
static inline void virt_irq_trace(unsigned id){
    if(id==30)timer_seen=1;
    for(unsigned i=0;i<2;i++)if(id==36+i&&(virt_hosts&(1u<<i)))usb_seen_irq|=1u<<i;
    if(ehci_count&&id==ehci_bus[0].irq)usb_seen_irq|=8;
    if(ohci_count&&id==ohci_bus[0].irq)usb_seen_irq|=4;
}
#endif
static inline void board_irq(unsigned id){
    if(d3_irq(id)||ir_irq(id)||rk_sense_irq(id)||audio_irq(id)||card_irq(id)||arm_nvme_irq(id)||hdmi_irq(id)||thermal_irq(id)||sar_irq(id)||mali_irq(id)||rk_rng_irq(id))return;
    if(rk_i2c_irq(&rtc_bus,id)){io_post(1u<<WAKE_BOARD);return;}
    if(!rtl_irq(id)&&!rga_irq(id)&&!ehci_irq(id)&&!ohci_irq(id))usb_host_irq(id);
}
#include "../../boot/arm64/events.h"
static void board_start(const void *dt){
    if(!rk_discover(dt,&hw))return;
#ifdef ARM_VIRT_TEST
    uart_start();
    virt_usb();
    arm_log("NativeOS ARM64 virt test\n");
#else
    arm_log("NativeOS " BOARD_MODEL " ARM64\n");
#endif
    char disk_id[16];
    unsigned workspace=tree_workspace(dt,disk_id);
    hw.fb=simplefb_pair(dt,&arm_extra);
    device("Interrupt controller",hw.gic,0x080000,0,"GICv3");
    device("Serial console",hw.uart,0x070000,hw.uart_irq,"UART");
    rk_resources(dt);
    hdmi_discover(dt);
    vop_discover(dt);
    rk_planes(dt,&hw.fb,&arm_extra);
    rga_discover(dt);
    mali_discover(dt);
#ifndef ARM_VIRT_TEST
    rk_pci_discover(dt);
#endif
    dwc3_discover(dt);
    usb2_discover(dt);
    memory();
    if(!gic_start()||!gic_route(hw.uart_irq,1)){arm_log("GIC unavailable\n");return;}
    uart_start();
    d3_attach();
    arm_nvme_discover(dt,workspace==ARM_NVME);
#ifndef ARM_VIRT_TEST
    rk_ethernet(dt,rtl_attach);
    rk_card(dt,workspace);
    rk_sd(dt,workspace);
#else
    virt_cards(workspace);
#endif
    rk_rng_attach(dt);
    rk_cpu_clocks(dt,hw.cpu_node);
    mali_probe();
    thermal_start(dt);
    hdmi_start();
    rx_attach(dt);
    arm_topology(&cpu_topology,hw.cpus);
    start_cores();
    rtc_attach(dt);
    ir_discover(dt);
    audio_attach(dt);
    hdmi_audio_attach(dt);
    jack_attach(dt);
    led_attach(dt);
    sar_attach(dt);
    if(hw.fb.pixels)device("Framebuffer",(uintptr_t)hw.fb.pixels,0x030000,0,"SimpleFB");
    __asm__ volatile("dsb sy; msr daifclr,#2; isb":::"memory");
    ArmBoard board={hw.fb,hw.ram,{workspace,disk_id}};
    arm_desktop(&board);
}
