// Both PC desktops drain outstanding work before releasing DMA owners.
static int drivers_idle(void){
#ifdef INFER_X64
    if(!model_idle())return 0;
#endif
    return radio_idle(NULL)&&!audio_busy()&&usb_idle();
}
// After shutdown notification the controller must never accept more I/O.
// A missing controller or an unconfirmed shutdown is a terminal error.
static int power_storage(void){
#ifdef NATIVE_PORTABLE
    if(ahci.selected)return ahci_shutdown();
#endif
    if(nv.stage!=20)return 1;
    UINT32 cc=reg_get(0x14);
    if(cc==~0u||!(cc&1)||(cc&(3u<<14)))return 0;
    reg_set(0x14,cc|(1u<<14));
    return io_register((void *)(UINTN)(nv.mmio+0x1c),4,14,8,5*hz,ticks_ms(1));
}

// New requests are fenced and client drivers have released their owners.
// Audio must release USB streams before the controllers stop.
static const char *drivers_stop(void){
    radio_stop();
    audio_quiesce();
    usb_quiesce();
    lab_enabled=esp_enabled=0;
    ws_disable();
    if(!power_storage()||!storage_irq_stop())return "Storage shutdown unconfirmed. Reset cancelled.";
    if(!ether_irq_stop())return "Ethernet IRQ shutdown unconfirmed. Reset cancelled.";
    return NULL;
}
