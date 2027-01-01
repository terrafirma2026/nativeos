// Attach-time policy with synthetic EP0 responses. The transfer tests
// separately exercise real xHCI rings and completion dispatch.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/usb/host/config.h"
#include "drivers/usb/classes/hid/hid.h"
typedef uint8_t UINT8;
typedef struct {unsigned ep;} XRing;
typedef struct {HidLayout layout;} MouseInput;
typedef struct {
    void *host;
    UsbInterfaces available;
    uint8_t *data;
    XRing rx,tx;
    MouseInput *mouse;
    HidKeys key_plan;
    unsigned retiring,protocol,in,packet,iface,led_sent;
} XSlot;
enum {MOUSE_STATE=2048,X_INTERRUPT_IN=7};
static const uint8_t key[]={5,1,9,6,161,1,133,7,5,7,25,224,41,231,117,1,149,8,129,2,
    117,8,149,1,129,1,5,8,25,1,41,5,117,1,149,5,145,2,149,3,145,1,
    5,7,25,0,41,101,117,8,149,6,129,0,192};
static const uint8_t mouse[]={5,1,9,2,161,1,9,48,9,49,117,8,149,2,129,6,192};
static unsigned desc_fail,refuse[2],request[2],detach;
static int xctrl(XSlot *s,unsigned req,unsigned val,unsigned index,unsigned bytes){
    assert(!s->retiring);
    if(req==0x681){
        assert(val==0x2200);
        if(detach)s->retiring=1;
        if(desc_fail&(1u<<index))return 0;
        if(index==3){
            assert(bytes==sizeof key+2+sizeof mouse);
            memcpy(s->data,key,sizeof key);
            s->data[sizeof key]=133;s->data[sizeof key+1]=3;
            memcpy(s->data+sizeof key+2,mouse,sizeof mouse);
            return 1;
        }
        const uint8_t *src=index==1?mouse:key;
        assert(bytes==(index==1?sizeof mouse:sizeof key));
        memcpy(s->data,src,bytes);return 1;
    }
    assert(req==0xb21&&val<2&&index<2);
    request[val]|=1u<<index;
    return !(refuse[val]&(1u<<index));
}
static void zero(uint8_t *p,unsigned n){memset(p,0,n);}
static int xring(void *h,XRing *r){(void)h;(void)r;return 1;}
static void xcontext(XSlot *s,int drop){assert(!s->retiring&&!drop);}
static void xendpoint(XSlot *s,XRing *r,unsigned ep,unsigned type,unsigned bytes,unsigned interval){
    assert(!r->ep&&type==X_INTERRUPT_IN&&bytes&&interval==0);r->ep=ep;(void)s;
}
static int xcommit_endpoints(XSlot *s){return s->rx.ep!=0;}
static void mouse_start(XSlot *s,UsbInterface f){assert(s->rx.ep==f.in);}
static void xinput_post(XSlot *s){assert(s->in==(s->mouse?s->tx.ep:s->rx.ep));}
static void xled(XSlot *s){assert(s->protocol&HID_KEYS);}
enum { X_BULK_IN=6,X_BULK_OUT=2 };
#include "drivers/usb/host/host_setup.h"
#include "drivers/usb/classes/hid/bind_hid.h"
static _Alignas(8) uint8_t page[4096];
static XSlot slot;
static int bind_device(const UsbConfig *cfg){
    slot=(XSlot){.data=page};
    request[0]=request[1]=0;
    return xhid(&slot,cfg);
}
int main(void){
    UsbConfig c={.count=2,.hid={
        {.number=0,.in=3,.bytes=32,.protocol=1,.descriptor=sizeof key},
        {.number=1,.in=5,.bytes=8,.protocol=2,.descriptor=sizeof mouse}}};
    assert(bind_device(&c)&&slot.protocol==3&&request[1]==3&&!request[0]);
    HidKeys *k=&slot.key_plan;
    assert(k->id==7&&k->bytes==9&&k->led&&k->led_id==7&&slot.packet==32);
    uint8_t report[9]={7,8,0,4};
    assert(hid_keyboard(k,report,9)==report+1&&!hid_keyboard(k,report,8));
    report[0]=8;assert(!hid_keyboard(k,report,9));
    // An unrelated Output ID must not move the LED report's bit offset.
    uint8_t combined[sizeof key+10];
    memcpy(combined,key,sizeof key-1);
    memcpy(combined+sizeof key-1,(uint8_t[]){133,2,117,8,149,64,145,2,192},9);
    HidLayout parsed;
    assert(hid_parse(&parsed,combined,sizeof key+8,32)==HID_KEYS);
    assert(parsed.key.led&&parsed.key.led_id==7);
    desc_fail=1;refuse[1]=2;
    assert(bind_device(&c)&&request[1]==2&&request[0]==3&&slot.protocol==3);
    assert(!slot.mouse->layout.count&&!slot.key_plan.bytes&&slot.packet==8);
    refuse[0]=1;
    assert(bind_device(&c)&&slot.protocol==2&&slot.mouse);
    refuse[0]=0;refuse[1]=0;
    c.hid[2]=c.hid[0];c.hid[2].number=2;c.hid[2].in=7;c.hid[2].protocol=0;c.count++;
    assert(bind_device(&c)&&slot.iface==2&&slot.protocol==3&&!request[0]&&request[1]==2);
    c.hid[0]=c.hid[2];c.count=1;desc_fail=4;
    assert(!bind_device(&c)&&!request[0]&&!request[1]);
    desc_fail=0;c.hid[0].number=3;c.hid[0].descriptor=sizeof key+2+sizeof mouse;
    assert(bind_device(&c)&&slot.protocol==3&&slot.in==slot.rx.ep&&!slot.tx.ep&&!request[1]&&!request[0]);
    detach=1;
    assert(!bind_device(&c)&&slot.retiring&&!slot.rx.ep);
    puts("PASS HID report priority, numbered keys, LEDs, boot alternates, partial receivers and detach");
}
