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
#include "drivers/usb/xhci/arm_irq.h"
int board_usb_irq(unsigned i,volatile uint32_t *iman){
    return usb_route_irq(i,pi_host.irq,iman);
}
static inline void board_irq(unsigned id){
    if(usb_host_irq(id))return;
    if(id==display_irq&&display_irq)pi_display_irq();
    else if(id==hw.genet_irq)genet_irq();
    else if(id==hw.usb_irq)usb_irq();
    else if(id==hw.i2c_irq&&rtc_phase)bsc_irq();
    else if(id==hw.spi_irq&&nor_active)spi_irq();
    else if(id==hw.sd_irq)pi_sd_irq(hw.sd);
}
#include "../../boot/arm64/events.h"
