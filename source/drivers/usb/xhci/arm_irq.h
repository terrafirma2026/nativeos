// One primary interrupter per host, on a dedicated ARM SPI. Publish the
// register before enabling its line and retire it only after masking it.
static struct {volatile uint32_t *iman;unsigned irq;} usb_route[USB_PORTS];
extern volatile uint64_t usb_irqs;
extern volatile uint32_t usb_notices[3];
_Static_assert(USB_PORTS<=3,"dedicated USB interrupt routes");
static int usb_route_irq(unsigned slot,unsigned id,volatile uint32_t *iman){
    if(slot>=USB_PORTS||id<32||id>=1020||id==hw.uart_irq)return 0;
    if(iman){
        if(usb_route[slot].iman)return 0;
        for(unsigned i=0;i<USB_PORTS;i++)if(usb_route[i].irq==id)return 0;
        usb_route[slot].iman=iman;
        usb_route[slot].irq=id;
        __asm__ volatile("":::"memory");
        if(gic_route(id,1))return 1;
    }else if(usb_route[slot].irq!=id||!gic_route(id,0))return 0;
    __asm__ volatile("":::"memory");
    usb_route[slot].irq=0;
    usb_route[slot].iman=NULL;
    return !iman;
}
static inline int usb_host_irq(unsigned id){
    for(unsigned i=0;i<USB_PORTS;i++)if(usb_route[i].irq==id&&id){
        volatile uint32_t *reg=usb_route[i].iman;
        if(*reg&1){*reg=3;usb_notices[i]++;usb_irqs++;}
        return 1;
    }
    return 0;
}
