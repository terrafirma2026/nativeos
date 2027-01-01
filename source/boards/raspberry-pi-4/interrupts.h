#include "core/interrupts/wake.h"
// GICv2. Interrupts capture input, the foreground dispatches it to the UI.
static inline int board_irq_ready(void){return hw.gic&&hw.cpu;}
static inline int board_pending(void){return usb_pending()||net.event||(rtc_phase&&bsc.result)||(nor_active&&spi0.result);}
static inline uint64_t board_deadline(uint64_t deadline){
    if(usb.due&&usb.due<deadline)deadline=usb.due;
    return arm_net_deadline(deadline);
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
    else if(id==hw.i2c_irq&&rtc_phase){bsc_irq();io_post(1u<<WAKE_BOARD);}
    else if(id==hw.spi_irq&&nor_active){spi_irq();io_post(1u<<WAKE_BOARD);}
    else card_irq(id);
}
#include "../../boot/arm64/events.h"
