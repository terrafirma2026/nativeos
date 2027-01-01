// Discovery, registration and withdrawal run on the I/O foreground.
// Append on discovery so a second controller cannot change the default.
#include "device.h"

static UsbDevicePort *first;
static uint32_t serial;

UsbDevicePort *usb_device_port(void){return first;}

// Invalidate borrowed pipes without changing the controller order.
void usb_device_renew(UsbDevicePort *p){
    if(!++serial)++serial;
    p->generation=serial;
}

int usb_device_register(UsbDevicePort *p){
    if(!p||p->generation||p->next||!p->configure||!p->connect||!p->endpoint||
       !p->submit||!p->enqueue||!p->cancel||!p->halt||!p->frame||
       (p->caps.remote_wake&&!p->wake))return 0;
    UsbDevicePort **tail=&first;
    while(*tail){
        if(*tail==p)return 0;
        tail=&(*tail)->next;
    }
    usb_device_renew(p);
    *tail=p;
    return 1;
}

int usb_device_unregister(UsbDevicePort *p){
    if(!p||!p->generation)return 0;
    UsbDevicePort **link=&first;
    while(*link&&*link!=p)link=&(*link)->next;
    if(!*link)return 0;
    *link=p->next;
    p->next=0;
    p->generation=0;
    return 1;
}
