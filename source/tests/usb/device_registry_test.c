// Link the same registry object as the controller, without any board defines.
#include <assert.h>
#include <stdio.h>
#include "drivers/usb/device/relay.h"

static uint8_t memory[64];
static unsigned calls;
static int configure(UsbDevicePort *self __attribute__((unused)),const UsbDeviceProfile *p){return p!=0;}
static int connect(UsbDevicePort *self __attribute__((unused)),int on){return on;}
static const UsbDeviceEndpoint *endpoint(UsbDevicePort *self __attribute__((unused)),unsigned a){
    static const UsbDeviceEndpoint ep={.data=memory,.payload=64,.type=USB_PIPE_BULK};
    calls++;
    return a==129?&ep:0;
}
static int submit(UsbDevicePort *self __attribute__((unused)),unsigned a,unsigned n){return a==129&&n<=64;}
static int enqueue(UsbDevicePort *self __attribute__((unused)),unsigned a,UsbTransfer *r){return submit(self,a,r->bytes);}
static int cancel(UsbDevicePort *self __attribute__((unused)),unsigned a){return a==129;}
static int halt(UsbDevicePort *self __attribute__((unused)),unsigned a,int on){return cancel(self,a)&&on;}
static unsigned frame(UsbDevicePort *self __attribute__((unused))){return 0;}
static void done(UsbTransfer *r,enum UsbDeviceEvent event,unsigned n){
    (void)r;(void)event;(void)n;
}
static void returned(UsbRelay *link,enum UsbDeviceEvent event,unsigned n){
    (void)link;(void)event;(void)n;
}

int main(void){
    UsbDevicePort first={.configure=configure,.connect=connect,.endpoint=endpoint,
        .submit=submit,.enqueue=enqueue,.cancel=cancel,.halt=halt,.frame=frame};
    UsbDevicePort middle=first,last=first;
    assert(!usb_device_port()&&!usb_device_next(NULL));
    assert(!usb_device_register(NULL)&&!usb_device_unregister(NULL));
    assert(!usb_device_register(&(UsbDevicePort){0}));
    first.caps.remote_wake=1;
    assert(!usb_device_register(&first));
    first.caps.remote_wake=0;
    assert(!usb_device_pipe(&first,129).owner&&!calls);
    assert(usb_device_register(&first)&&!usb_device_register(&first));
    assert(usb_device_register(&middle)&&usb_device_register(&last));
    assert(usb_device_port()==&first&&usb_device_next(&first)==&middle);
    assert(usb_device_next(&middle)==&last&&!usb_device_next(&last));
    UsbTransfer r={.data=memory,.bytes=64,.done=done};
    UsbPipe keep=usb_device_pipe(&last,129),old=usb_device_pipe(&middle,129);
    UsbRelay relay={0};
    unsigned lookups=calls;
    assert(usb_relay_send(&relay,keep,(uint8_t[]){42},1,returned));
    assert(calls==lookups+1&&memory[0]==42);
    assert(usb_pipe_submit(&old,&r)&&usb_pipe_cancel(&old));
    assert(usb_device_unregister(&middle)&&!usb_device_unregister(&middle));
    assert(usb_device_next(&first)==&last&&!usb_device_next(&middle));
    unsigned before=calls;
    assert(!usb_relay_send(&relay,old,(uint8_t[]){0},1,returned));
    assert(calls==before&&memory[0]==42);
    assert(!usb_pipe_submit(&old,&r)&&!usb_pipe_cancel(&old)&&calls==before);
    assert(usb_device_register(&middle)&&usb_device_next(&last)==&middle);
    assert(!usb_pipe_submit(&old,&r)&&!usb_pipe_cancel(&old)&&calls==before);
    UsbPipe fresh=usb_device_pipe(&middle,129);
    assert(usb_pipe_submit(&fresh,&r)&&usb_pipe_cancel(&fresh));
    assert(usb_device_unregister(&first)&&usb_device_port()==&last);
    assert(usb_device_unregister(&middle)&&!usb_device_next(&last));
    assert(usb_pipe_submit(&keep,&r)&&usb_pipe_cancel(&keep));
    assert(usb_device_unregister(&last)&&!usb_device_port());
    puts("PASS USB device discovery, stable order, removal and stale port generations");
}
