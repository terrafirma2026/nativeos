// Pin-capable drivers keep the device masked until its cause registers
// are ready. A retry requires a stopped source and a confirmed release.
static unsigned irq_pin(Device *d,IntxSource *pin,volatile UINTN *events,
                        volatile UINT32 *status,volatile UINT32 *mask){
#ifdef __i386__
    (void)d;(void)pin;(void)events;(void)status;(void)mask;
    return IRQ_NONE;
#else
    return pin?intx_claim(d,pin,0,events,status,mask):IRQ_NONE;
#endif
}
static inline unsigned device_vectors(Device *d,UINT16 vector,unsigned slots){
    return device_messages(d,vector,slots,1);
}
static unsigned irq_prepare(Device *d,UINT16 vector,unsigned slots,IntxSource *pin,
                            volatile UINTN *events,volatile UINT32 *status,volatile UINT32 *mask){
    if(!clock_ready||!d)return IRQ_NONE;
    if(d->msi||d->msix)return device_vectors(d,vector,slots);
    return irq_pin(d,pin,events,status,mask);
}
// Clear the published mode only after a confirmed teardown. A busy
// worker may still be using the pin record and its device registers.
static __attribute__((cold)) int irq_stop(Device *d,unsigned *mode,IntxSource *pin){
    if(!*mode)return 1;
#ifdef __i386__
    (void)pin;
#else
    if(*mode==IRQ_INTX){
        if(!pin||!intx_release(pin))return 0;
    }else
#endif
    if(!device_interrupts(d,*mode,0,0))return 0;
    *mode=IRQ_NONE;
    return 1;
}
static __attribute__((cold)) int irq_arm(Device *d,unsigned *mode,unsigned slots,IntxSource *pin){
    if(!*mode)return 0;
#ifndef __i386__
    if(*mode==IRQ_INTX){if(pin&&intx_enable(pin))return 1;}
    else
#endif
    if(device_interrupts(d,*mode,slots,1))return 1;
    irq_stop(d,mode,pin);
    return 0;
}
// VirtIO queues name an MSI-X slot. Never program MSI as a substitute.
static inline int device_msix_start(Device *d,UINT16 vector,unsigned *mode){
    if(!clock_ready||!d||*mode||!d->msix)return 0;
    *mode=device_messages(d,vector,1,0);
    return irq_arm(d,mode,1,NULL);
}
// A stopped device may try another supported route only after release.
// Drivers with separate prepare/arm phases configure their own cause tables.
static __attribute__((cold)) int irq_route(Device *d,UINT16 vector,unsigned slots,int allow_msi,unsigned *mode,
        IntxSource *pin,volatile UINTN *events,volatile UINT32 *status,volatile UINT32 *mask){
    if(!clock_ready||!d||*mode)return 0;
    if((allow_msi&&d->msi)||(slots&&d->msix)){
        *mode=device_messages(d,vector,slots,allow_msi);
        unsigned first=*mode;
        if(irq_arm(d,mode,slots,NULL))return 1;
        if(*mode)return 0;
        if(allow_msi&&slots&&d->msi&&d->msix&&first!=IRQ_MSI){
            *mode=device_vectors(d,vector,0);
            if(irq_arm(d,mode,0,NULL))return 1;
            if(*mode)return 0;
        }
    }
    *mode=irq_pin(d,pin,events,status,mask);
    return irq_arm(d,mode,slots,pin);
}
static inline int irq_start(Device *d,UINT16 vector,unsigned slots,unsigned *mode,
        IntxSource *pin,volatile UINTN *events,volatile UINT32 *status,volatile UINT32 *mask){
    return irq_route(d,vector,slots,1,mode,pin,events,status,mask);
}
static int device_irq_start(Device *d,UINT16 vector,unsigned slots,unsigned *mode){
    return irq_start(d,vector,slots,mode,NULL,NULL,NULL,NULL);
}
