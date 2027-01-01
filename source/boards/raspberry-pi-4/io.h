// Pi 4 PCIe bridge, GIC routing and board services.
static volatile uint32_t *iman;
static volatile uint8_t *mapped(Device *d,unsigned index,unsigned bytes){
    return !index&&bytes<=d->length[0]?(volatile uint8_t *)pi_host.mmio:NULL;
}
static unsigned pci_read(unsigned key,unsigned off){
    return key==pi_host.endpoint.key?*(volatile uint32_t *)(pi_host.cfg+off):~0u;
}
static void pci_write16(unsigned key,unsigned off,unsigned value){
    if(key==pi_host.endpoint.key&&off==4)*(volatile uint32_t *)(pi_host.cfg+off)=value&65535;
}
static int usb_irq_start(Device *d,unsigned *mode,IntxSource *pin,volatile UINT32 *reg){
    if(d!=&pi_host.endpoint||!pi_host.irq)return 0;
    iman=reg;
    if(!pi_intx(1)){iman=NULL;return 0;}
    pin->line=pi_host.irq;
    *mode=IRQ_INTX;
    pci_write16(d->key,4,pci_read(d->key,4)&~0x400u);
    return !(pci_read(d->key,4)&0x400);
}
static int usb_irq_stop(Device *d,unsigned *mode,IntxSource *pin){
    if(!*mode)return 1;
    pci_write16(d->key,4,pci_read(d->key,4)|0x400);
    if(pin->line!=pi_host.irq||!pi_intx(0))return 0;
    iman=NULL;*mode=0;
    return 1;
}
void pi_xirq(void){
    if(iman&&(*iman&1)){*iman=3;usb_irqs++;}
}
#include "../../boot/arm64/usb.h"
#include "drivers/gpu/bcm2711.h"
static int header_step(void *ctx,Engine *turn){
    uint64_t end=*(uint64_t *)ctx;
    if(pi_header_done(!tick_before(turn->now,end))){
        // A clock may arrive after the first desktop frame.
        refresh=1;desk.dirty=1;
        return IO_DONE;
    }
    engine_due(turn,end);
    return IO_PENDING;
}
static void board_io_start(void){
    if(pi_header_start()){
        static IoWork job;
        static uint64_t end;
        end=ticks()+ticks_ms(100);
        if(!io_submit(&job,header_step,&end,&job))pi_header_done(1);
    }
    if(pi_host.cfg)usb_online(&pi_host.endpoint,&pi_host.endpoint,pi_host.index);
    bcm_start();
}
