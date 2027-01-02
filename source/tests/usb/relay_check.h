#include "drivers/usb/routes.h"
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

// Real class job and port queues, with a synthetic 512-byte host endpoint.
static UsbRoutes routes;
static UsbTransfer *host_job;
static void usb_class_scan(unsigned id){(void)id;}
static void route_wake(void *owner){(void)owner;}
static int usb_class_queue(void *owner,unsigned ep,UsbTransfer *r){
    (void)owner;
    assert(!host_job&&(ep==6||ep==7));
    host_job=r;return 1;
}
static void route_event(UsbClass *c,unsigned e){usb_routes_host(&routes,c,e);}
static void one_packet(UsbRoute *r,unsigned n){
    assert(n==9&&r->group==&routes);
    usb_routes_stop(&routes,USB_DEV_COMPLETE);
}
static void route_begin(UsbDevicePort *p,unsigned dir){
    static UsbClass source={.id=7,.event=route_event};
    static UsbRoute path;
    static UsbBinding b;
    static uint8_t data[4096] __attribute__((aligned(4096)));
    unsigned ep=6+dir;
    b=(UsbBinding){.driver=&source,.mask=1u<<ep,.wake=route_wake};
    b.endpoint[ep]=(UsbClassEndpoint){512,USB_PIPE_BULK,0};
    b.next[dir?3:0]=data;
    assert(usb_class_register(&source));
    source.bound=&b;routes.complete=one_packet;
    // This attachment owns one direction only. The reverse address must
    // never reach the controller, even for an endpoint service request.
    UsbSetup reverse={.index=usb_address_from_dci(ep^1)};
    assert(!usb_class_service(&b,USB_CANCEL,reverse,0,NULL));
    assert(usb_routes_match(&b,0,p,&path,1)==1);
    assert(usb_routes_start(&routes,&source,p,&path,1));
    uint8_t *src=dir?host_job->data:path.relay.from.data;
    for(unsigned i=0;i<9;i++)src[i]=i+1;
}
static void route_host_return(void){
    UsbTransfer *r=host_job;
    assert(r);
    for(unsigned i=0;i<9;i++)assert(r->data[i]==i+1);
    host_job=NULL;
    r->done(r,USB_DEV_COMPLETE,9);
}
