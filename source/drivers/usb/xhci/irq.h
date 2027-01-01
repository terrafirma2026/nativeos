// One event ring per controller. PC routing chooses MSI-X, MSI or shared INTx.
static int usb_irq_start(unsigned slot,Device *d,unsigned *mode,IntxSource *pin,volatile UINT32 *iman){
    unsigned vector=!slot?VECTOR_USB:slot==1?VECTOR_USB_SECOND:VECTOR_USB_SHARED;
#ifndef __i386__
    pin->route=usb_notices+slot;
#endif
    return irq_start(d,vector,1,mode,pin,&usb_irqs,iman,iman);
}
static int usb_irq_stop(Device *d,unsigned *mode,IntxSource *pin){
    return irq_stop(d,mode,pin);
}
