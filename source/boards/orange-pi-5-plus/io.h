// DWC3 host mode exposes native xHCI registers without a PCI function.
#define XHCI_PLATFORM_MMIO
static volatile uint8_t *mapped(Device *d,unsigned index,unsigned bytes){
    return !index&&bytes<=d->length[0]?(volatile uint8_t *)(uintptr_t)d->bar[0]:NULL;
}
static int usb_irq_start(Device *d,unsigned *mode,IntxSource *pin,volatile UINT32 *reg){
    if(!board_usb_irq(d->key,reg))return 0;
    pin->line=d->key;
    *mode=IRQ_INTX;
    return 1;
}
static int usb_irq_stop(Device *d,unsigned *mode,IntxSource *pin){
    if(*mode&&!board_usb_irq(d->key,NULL))return 0;
    *mode=0;
    return 1;
}
void arm_xirq(void){usb_irqs++;}
#include "../../boot/arm64/usb.h"
static void board_io_start(void){
    if(host_count)usb_online(hosts,hosts,host_first);
}
