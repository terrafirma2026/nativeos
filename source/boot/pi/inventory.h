static void board_device_info(unsigned i,PciInfo *device){
    if(pi_host.cfg&&i==pi_host.index&&xhost_count){
        device->driver="xHCI";device->ports=xhosts[0].ports;
        device->status=xhosts[0].state==X_RUNNING?DEVICE_RUNNING:DEVICE_STOPPED;
        device->reason=xirq_error(xhosts[0].state);
    }
}
static unsigned hw_usb_count(void){return xhci_count()+(pi_hid.role!=0);}
static UsbInfo hw_usb(unsigned i){
    if(!pi_hid.role||i)return xhci_device(i-(pi_hid.role!=0));
    return (UsbInfo){.controller=pi_controller,.port=1,.vid=pi_hid.vendor,.pid=pi_hid.product,
        .cls=3,.protocol=pi_hid.role,.ready=1,.speed=pi_hid.speed,
        .interval_us=pi_hid.interval,.boot=pi_hid.role};
}
