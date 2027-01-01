static void board_device_info(unsigned i,PciInfo *device){
    if(i<host_first||i-host_first>=xhost_count)return;
    XHost *h=&xhosts[i-host_first];
    device->driver="xHCI";device->ports=h->ports;
    device->status=h->state==X_RUNNING?DEVICE_RUNNING:DEVICE_STOPPED;
    device->reason=xirq_error(h->state);
}
