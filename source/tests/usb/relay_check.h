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
static UsbTransfer *host_job,*host_next;
static void usb_class_scan(unsigned id){(void)id;}
static void route_wake(void *owner){(void)owner;}
static int usb_class_queue(void *owner,unsigned ep,UsbTransfer *r){
    (void)owner;
    assert(!host_next&&(ep==6||ep==7));
    if(host_job)host_next=r;
    else host_job=r;
    return 1;
}
static void route_event(UsbClass *c,unsigned e){usb_routes_host(&routes,c,e);}
static unsigned packets_left;
static void one_packet(UsbRoute *r,unsigned n){
    assert(n==9&&r->group==&routes);
    if(!--packets_left)usb_routes_stop(&routes,USB_DEV_COMPLETE);
}
static UsbClass relay_source={.id=7,.event=route_event};
static UsbBinding relay_binding;
static UsbRoute path;
static UsbRoute lanes[2];
static void *route_page(void *owner,unsigned pages){
    static uint8_t second[4096] __attribute__((aligned(4096)));
    (void)owner;assert(pages==1);return second;
}
static void test_ep0_open(void){
    static uint8_t data[4096] __attribute__((aligned(4096)));
    relay_binding=(UsbBinding){.driver=&relay_source,.wake=route_wake};
    relay_binding.next[0]=data;
    assert(usb_class_register(&relay_source));relay_source.bound=&relay_binding;
    UsbSetup oversized={.type=0xc0,.request=1,.length=65};
    assert(usb_routes_control(&routes,&relay_source,usb_device_port(),oversized,NULL,64)==-1);
    assert(!relay_binding.service&&usb_routes_idle(&routes));
}
static int forward_control(const UsbSetup *q,uint8_t *data,unsigned cap){
    return usb_routes_control(&routes,&relay_source,usb_device_port(),*q,data,cap);
}
static void test_ep0_return(void){
    UsbJob *j=relay_binding.service;
    assert(j&&j->op==USB_CONTROL&&j->request.bytes==12&&!usb_routes_idle(&routes));
    relay_binding.service=NULL;
    if(j->address)memcpy(j->request.data,"reply",5);
    else assert(!memcmp(j->request.data,"source write",12));
    usb_class_done(&j->request,USB_DEV_COMPLETE,j->address?5:12);
    assert(usb_routes_idle(&routes));
}
static void route_begin_kind(UsbDevicePort *p,unsigned dir,unsigned kind,uint8_t *buffers){
    static uint8_t data[4096] __attribute__((aligned(4096)));
    static uint8_t cfg[]={9,2,34,0,1,1,0,128,0,9,4,0,0,0,255,0,0,0,
                         9,4,0,1,1,255,0,0,0,7,5,3,1,0,20,1};
    unsigned ep=6+dir;
    int iso=kind==USB_PIPE_ISO;
    UsbBinding *b=&relay_binding;
    *b=(UsbBinding){.driver=&relay_source,.mask=1u<<ep,.wake=route_wake,.config=cfg,.speed=3,.allocate=route_page};
    cfg[29]=usb_address_from_dci(ep);
    b->alt[0]=1;
    b->endpoint[ep]=(UsbClassEndpoint){iso?3072:512,kind,0};
    b->next[dir?(iso?6:3):0]=data;
    assert(usb_class_register(&relay_source));
    relay_source.bound=b;routes.complete=one_packet;
    // This attachment owns one direction only. The reverse address must
    // never reach the controller, even for an endpoint service request.
    UsbSetup reverse={.index=usb_address_from_dci(ep^1)};
    assert(!usb_class_service(b,USB_CANCEL,reverse,0,NULL));
    if(iso){
        cfg[33]=2;assert(!usb_routes_match(b,0,p,&path,1));cfg[33]=1;
    }
    assert(usb_routes_match(b,0,p,&path,1)==1);
    packets_left=buffers?2:1;
    if(buffers){
        lanes[0]=lanes[1]=(UsbRoute){.source=path.source,.target=path.target,.iso_data=buffers,.iso_bytes=3072};
        assert(!usb_routes_start(&routes,&relay_source,p,lanes,2));
        lanes[1].iso_data+=3072;
        assert(usb_routes_start(&routes,&relay_source,p,lanes,2));
        assert(host_job&&host_next);
        for(unsigned i=0;i<9;i++)host_next->data[i]=i+21;
    }else assert(usb_routes_start(&routes,&relay_source,p,&path,1));
    uint8_t *src=dir?host_job->data:path.relay.from.data;
    for(unsigned i=0;i<9;i++)src[i]=i+1;
}
static void route_begin(UsbDevicePort *p,unsigned dir){route_begin_kind(p,dir,USB_PIPE_BULK,NULL);}
static void route_host_return(void){
    UsbTransfer *r=host_job;
    assert(r);
    for(unsigned i=0;i<9;i++)assert(r->data[i]==i+1);
    host_job=host_next;host_next=NULL;
    r->done(r,USB_DEV_COMPLETE,9);
}
static void route_pair_ready(void){
    route_host_return();
    UsbTransfer *r=host_job;host_job=NULL;
    r->done(r,USB_DEV_COMPLETE,9);
    assert(lanes[0].relay.packet.data[8]==9&&lanes[1].relay.packet.data[8]==29);
    assert(lanes[0].relay.packet.queued&&lanes[1].relay.packet.queued);
}
static void route_pair_finished(void){
    assert(usb_routes_idle(&routes)&&routes.result==USB_DEV_COMPLETE);
    assert(host_job&&!host_next&&!relay_source.bound);
    host_job->done(host_job,USB_DEV_CANCELLED,0);host_job=NULL;
    assert(!relay_binding.pending);
}
