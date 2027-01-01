// Pi 4 PCIe bridge, GIC routing and board services.
static volatile uint8_t *mapped(Device *d,unsigned index,unsigned bytes){
    return !index&&bytes<=d->length[0]?(volatile uint8_t *)pi_host.mmio:NULL;
}
static unsigned pci_read(unsigned key,unsigned off){
    return key==pi_host.endpoint.key?*(volatile uint32_t *)(pi_host.cfg+off):~0u;
}
static void pci_write16(unsigned key,unsigned off,unsigned value){
    if(key==pi_host.endpoint.key&&off==4)*(volatile uint32_t *)(pi_host.cfg+off)=value&65535;
}
static int usb_irq_start(unsigned slot,Device *d,unsigned *mode,IntxSource *pin,volatile UINT32 *reg){
    (void)slot;
    if(d!=&pi_host.endpoint||!pi_host.irq)return 0;
    if(!board_usb_irq(0,reg))return 0;
    pin->line=pi_host.irq;
    *mode=IRQ_INTX;
    pci_write16(d->key,4,pci_read(d->key,4)&~0x400u);
    if(!(pci_read(d->key,4)&0x400))return 1;
    if(board_usb_irq(0,NULL))*mode=0;
    return 0;
}
static int usb_irq_stop(Device *d,unsigned *mode,IntxSource *pin){
    if(!*mode)return 1;
    if(d!=&pi_host.endpoint||pin->line!=pi_host.irq)return 0;
    pci_write16(d->key,4,pci_read(d->key,4)|0x400);
    if(!(pci_read(d->key,4)&0x400)||!board_usb_irq(0,NULL))return 0;
    *mode=0;
    return 1;
}
#include "../../boot/arm64/usb.h"
#include "drivers/gpu/bcm2711.h"
static void board_io_start(void){
    if(pi_host.cfg)usb_online(&pi_host.endpoint,&pi_host.endpoint,pi_host.index);
    if(arm_screen())bcm_start();
}
