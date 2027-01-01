// GICv2. Interrupts capture input, the foreground dispatches it to the UI.
static inline int board_irq_ready(void){return hw.gic&&hw.cpu;}
static inline int board_pending(void){return usb_pending()||net.event;}
static inline uint64_t board_deadline(uint64_t deadline){
    if(usb.due&&usb.due<deadline)deadline=usb.due;
    if(net.due&&net.due<deadline)deadline=net.due;
    if(wired.phase==NET_ONLINE&&!disconnected&&transport_due<deadline)deadline=transport_due;
    return deadline;
}
static inline void board_dispatch(void){genet_step();usb_step();}
#include "../../boot/arm64/events.h"

// Route shared peripheral lines to the boot CPU. Private timer IRQs
// already belong to this core and have no writable target byte.
static void gic_enable(unsigned id){
    if(id>=32)*(volatile uint8_t *)(hw.gic+0x800+id)=1;
    write32(hw.gic+0x100+(id/32)*4,1u<<(id%32));
}
static void interrupts_start(void){
    if(!hw.gic||!hw.cpu)return;
    write32(hw.gic,1);
    write32(hw.cpu+4,255);write32(hw.cpu,1);
    gic_enable(30);
    if(hw.uart&&hw.uart_irq){
        gic_enable(hw.uart_irq);
        write32(hw.uart+0x38,0x50);
    }
    __asm__ volatile("dsb sy; msr daifclr,#2; isb":::"memory");
}
int pi_intx(int on){
    unsigned id=pi_host.irq;
    if(!id||!hw.gic||!hw.cpu)return 0;
    if(on)gic_enable(id);
    else write32(hw.gic+0x180+(id/32)*4,1u<<(id%32));
    return 1;
}
void arm_irq(void){
    unsigned ack=read32(hw.cpu+12),id=ack&1023;
    if(id>=1020)return;
    foreground_irqs++;
    if(id==30)__asm__ volatile("msr cntp_ctl_el0,xzr; isb":::"memory");
    else if(id==pi_host.irq)pi_xirq();
    else if(id==display_irq&&display_irq)pi_display_irq();
    else if(id==hw.genet_irq)genet_irq();
    else if(id==hw.usb_irq)usb_irq();
    else if(id==hw.i2c_irq&&rtc_phase)bsc_irq();
    else if(id==hw.spi_irq&&nor_active)spi_irq();
    else if(id==hw.sd_irq){
        uint32_t flags=read32(hw.sd+0x30);
        write32(hw.sd+0x30,flags);
        pi_sd_irq(flags);
    }
    else if(id==hw.uart_irq){
        for(unsigned n=0;n<32&&!(read32(hw.uart+0x18)&16);n++){
            arm_serial(read32(hw.uart));
        }
        write32(hw.uart+0x44,0x50);
    }
    __asm__ volatile("dsb sy":::"memory");
    write32(hw.cpu+16,ack);
}
