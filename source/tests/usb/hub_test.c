#include <assert.h>
#include <stdio.h>
#include "drivers/usb/host/config.h"
#include "drivers/usb/classes/hub.h"
static uint8_t data[12];
static unsigned calls,features;
static int request(void *ctx,UsbSetup q){
    assert(ctx==data);
    calls++;
    if(q.request==6)return q.type==0xa0&&q.value==data[1]*256&&q.length==(data[1]==0x29?7:12);
    if(!q.request)return q.type==(q.index?0xa3:0xa0)&&q.length==4;
    assert(q.request==1&&q.type==(q.index?0x23:0x20)&&!q.length&&q.value<32);
    features|=1u<<q.value;
    return 1;
}
static void requests(void){
    UsbHub h={data,request,data,0};
    data[0]=10;data[1]=0x29;data[2]=8;
    assert(hub_descriptor(h,2)&&!hub_descriptor(h,1));
    data[0]=9;assert(!hub_descriptor(h,2));
    data[2]=0;assert(!hub_descriptor(h,2));
    data[0]=11;data[2]=16;assert(!hub_descriptor(h,3));
    data[2]=15;assert(hub_descriptor(h,2));
    h.ss=1;data[1]=0x2a;data[0]=12;assert(hub_descriptor(h,2));
    data[0]=data[1]=data[2]=data[3]=255;
    assert(!hub_bitmap(NULL,0,8)&&hub_bitmap(data,1,15)==255&&hub_bitmap(data,2,8)==511);
    assert(hub_bitmap(data,2,15)==65535&&hub_bitmap(data,2,3)==15);
    uint32_t st;
    calls=0;
    assert(hub_read(h,8,&st)&&st==UINT32_MAX&&calls==7);
    assert(features==((1u<<16)|(1u<<19)|(1u<<20)|(1u<<29)|(1u<<25)|(1u<<26)));
    h.ss=0;features=calls=0;
    assert(hub_read(h,15,&st)&&calls==6&&features==0x1f0000);
    features=calls=0;
    assert(hub_read(h,0,NULL)&&calls==3&&features==3);
    puts("PASS hub descriptors, short masks, bounds and hub, USB 2 and SuperSpeed change acknowledgements");
}
int main(void){
    requests();
    unsigned path=0;
    for(unsigned i=1;i<=5;i++){
        unsigned child=usb_child(path,i);
        assert(child&&usb_parent(child)==path&&usb_depth(child)==i);
        assert(usb_branch(path,child)&&!usb_branch(child,path));
        path=child;
    }
    assert(path==0x54321&&!usb_child(path,1));
    assert(usb_branch(0x321,path)&&!usb_branch(0x421,path));
    assert(!usb_child(0,0)&&!usb_child(0,16)&&usb_child(0xffff,15)==0xfffff);
    unsigned tt=usb_translator(0,42,3,9,1);
    assert(tt==(42|(9<<8)));
    assert(usb_translator(tt,77,1,4,2)==tt);
    assert(!usb_translator(0,42,3,9,3));
    assert(!usb_translator(0,42,4,9,4));
    uint8_t d[]={9,2,25,0,1,1,0,128,50,9,4,0,0,1,9,0,0,0,7,5,129,3,2,0,12};
    UsbConfig c;
    assert(usb_parse_config(&c,d,sizeof d,1,0x4321)&&c.function.cls==9);
    assert(!usb_parse_config(&c,d,sizeof d,1,path));
    assert(!usb_parse_config(&c,d,sizeof d,2,0));
    d[14]=3;d[15]=1;d[16]=1;d[22]=8;
    assert(usb_parse_config(&c,d,sizeof d,1,path)&&c.function.cls==USB_HID&&c.hid[0].in==3);
    puts("PASS hub depth, route boundaries, siblings, inherited transaction translator and terminal HID");
}
