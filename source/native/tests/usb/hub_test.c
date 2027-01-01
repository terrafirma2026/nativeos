#include <assert.h>
#include <stdio.h>
#include "drivers/usb/host/config.h"
int main(void){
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
