#include "drivers/usb/device/device.h"
#include "drivers/usb/device/relay.h"
static UsbRelay test_route;
static int test_returns;
static void test_returned(UsbRelay *link,enum UsbDeviceEvent status,unsigned n){
    assert(link==&test_route&&status==USB_DEV_COMPLETE&&n==9);
    test_returns++;
}
static void test_relay_begin(UsbDevicePort *p){
    UsbPipe a=usb_device_pipe(p,1),b=usb_device_pipe(p,129);
    assert(a.capacity==512&&b.capacity==512);
    assert(usb_relay_start(&test_route,a,b,test_returned));
    assert(!usb_relay_start(&test_route,a,b,test_returned));
    for(unsigned i=0;i<9;i++)a.data[i]=i*31;
}
static void test_relay_forwarded(void){
    assert(test_route.sending&&test_route.packet.queued&&test_route.packet.bytes==9);
    for(unsigned i=0;i<9;i++)assert(test_route.to.data[i]==i*31);
}
