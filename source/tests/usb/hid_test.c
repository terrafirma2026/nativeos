#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/usb/host/config.h"
#include "drivers/usb/classes/hid/hid.h"

static void interfaces(void){
    uint8_t d[]={9,2,59,0,2,1,0,128,50,
        9,4,0,0,1,3,1,1,0, 9,33,17,1,0,1,34,63,0, 7,5,129,3,8,0,4,
        9,4,1,0,1,3,0,0,0, 9,33,17,1,0,1,34,123,0, 7,5,130,3,64,0,1};
    UsbConfig c;
    assert(usb_parse_config(&c,d,sizeof d,3,0));
    assert(c.hid[0].in==3&&c.hid[0].interval==3);
    assert(c.count==2&&c.hid[1].in==5&&c.hid[1].bytes==64);
    assert(!c.hid[1].interval&&c.hid[1].descriptor==123);
    unsigned exp;
    for(unsigned i=1;i<=4;i++)assert(usb_interval(3,i,&exp)&&exp==i-1);
    assert(usb_interval(1,1,&exp)&&exp==3);
    assert(usb_interval(2,10,&exp)&&exp==6);
    assert(!usb_interval(3,0,&exp)&&!usb_interval(3,17,&exp));
    d[58]=0;assert(!usb_parse_config(&c,d,sizeof d,3,0));d[58]=1;
    d[52]=8;assert(!usb_parse_config(&c,d,sizeof d,3,0));
    d[52]=7;d[17]=0;d[37]=1;
    assert(!usb_parse_config(&c,d,sizeof d,3,0)); // alternate without default
    d[37]=0;d[39]=255;
    assert(usb_parse_config(&c,d,sizeof d,3,0)&&c.hid[0].in&&c.count==1);
}
static void standard(void){
    uint8_t d[]={0x05,1,0x09,2,0xa1,1,0x05,9,0x19,1,0x29,3,0x75,1,0x95,3,0x81,2,
        0x75,5,0x95,1,0x81,1,0x05,1,0x09,0x30,0x09,0x31,0x09,0x38,0x75,8,0x95,3,0x81,6,0xc0};
    HidLayout l;
    assert(hid_parse(&l,d,sizeof d,4)&&l.report[0].bytes==4);
    HidMotion m={0};
    assert(hid_decode(&l,(uint8_t[]){5,128,127,255},4,&m));
    assert(m.buttons==5&&m.x==-128&&m.y==127&&m.wheel==-1);
    assert(!hid_parse(&l,d,sizeof d,3));
    for(unsigned i=0;i<sizeof d;i++)assert(!hid_parse(&l,d,i,8));
    d[37]=2;assert(!hid_parse(&l,d,sizeof d,8));d[37]=6;
    uint8_t numbered[sizeof d+2]={0x85,3};
    memcpy(numbered+2,d,sizeof d);
    assert(hid_parse(&l,numbered,sizeof numbered,5)&&l.report[0].id==3);
    assert(!hid_parse(&l,numbered,sizeof numbered,4));
}
static void gaming(void){
    // Separate button and motion IDs, a vendor prefix, reversed axes,
    // independent feature bits, a 16-bit wheel and a 12-byte input packet.
    uint8_t d[]={5,1,9,2,0xa1,1,0x85,1,5,9,0x19,1,0x29,16,0x75,1,0x95,16,0x81,2,
        0x85,7,0x75,8,0x95,5,0x81,1,0xb1,2,0xa4,5,1,9,0x31,9,0x30,9,0x38,
        0x75,16,0x95,3,0x81,6,0xb4,0xc0};
    HidLayout l;
    assert(hid_parse(&l,d,sizeof d,64)&&l.count==2);
    assert(l.report[0].bytes==3&&l.report[1].bytes==12);
    HidMotion m={0};
    uint8_t p[]={7,0,0,0,0,0,0,128,0xff,0x7f,0xfe,0xff};
    assert(hid_decode(&l,(uint8_t[]){1,24,128},3,&m)&&m.buttons==0x8018);
    for(unsigned i=0;i<sizeof p;i++)assert(!hid_decode(&l,p,i,&m));
    assert(hid_decode(&l,p,sizeof p,&m)&&m.buttons==0x8018);
    assert(m.x==32767&&m.y==-32768&&m.wheel==-2);
    p[0]=9;assert(!hid_decode(&l,p,sizeof p,&m));
    assert(hid_decode(&l,(uint8_t[]){1,0,0},3,&m)&&!m.buttons&&!m.x&&!m.y&&!m.wheel);
    assert(!hid_parse(&l,d,sizeof d,8));
    uint8_t packed[]={5,1,9,2,0xa1,1,9,48,9,49,0x75,12,0x95,2,0x81,6,0xc0};
    assert(hid_parse(&l,packed,sizeof packed,3));
    assert(hid_decode(&l,(uint8_t[]){0,0xf8,0x7f},3,&m)&&m.x==-2048&&m.y==2047);
    assert(!hid_parse(&l,(uint8_t[]){0xb4},1,8));
    assert(!hid_parse(&l,(uint8_t[]){0x75,32,0x97,255,255,255,255,0x81,2},9,8));
}
static void sparse_ids(void){
    const uint8_t ids[HID_IDS]={255,1,128,17,53,202,2,9};
    uint8_t d[11+8*(HID_IDS+1)]={5,1,9,2,161,1,117,8,149,2};
    unsigned n=10;
    HidLayout l;HidMotion m={0};
    for(unsigned i=0;i<HID_IDS;i++){
        uint8_t fields[]={133,ids[i],9,48,9,49,129,6};
        memcpy(d+n,fields,sizeof fields);
        n+=sizeof fields;
    }
    d[n]=192;
    assert(hid_parse(&l,d,n+1,3)==HID_POINTER&&l.count==HID_IDS);
    for(unsigned id=0;id<256;id++){
        uint8_t report[]={id,1,255};
        int known=memchr(ids,id,sizeof ids)!=NULL;
        assert(hid_decode(&l,report,sizeof report,&m)==known);
        if(known)assert(m.x==1&&m.y==-1);
    }
    d[10]=129;d[11]=1; // mixed unnumbered padding and numbered inputs
    assert(!hid_parse(&l,d,n+1,5));
    d[10]=133;d[11]=ids[0];
    memcpy(d+n,(uint8_t[]){133,3,9,48,9,49,129,6,192},9);
    assert(!hid_parse(&l,d,sizeof d,3)); // ninth supported report
}
static void composite(void){
    uint8_t d[]={9,2,72,0,3,1,0,128,50,
        9,4,0,0,2,8,6,80,0, 7,5,129,2,0,2,0,7,5,1,2,0,2,0,
        8,11,1,2,3,0,0,0,
        9,4,1,0,1,3,1,1,0,7,5,130,3,8,0,4,
        9,4,2,0,1,255,0,0,0,7,5,131,3,8,0,4};
    UsbConfig c;
    assert(sizeof d==72&&usb_parse_config(&c,d,sizeof d,3,0));
    assert(c.function.cls==USB_STORAGE&&c.count==1&&c.hid[0].number==1);
    usb_claim(&c.interfaces,1);
    assert(usb_remaining(&c.interfaces,d)&&usb_has(&c.interfaces,0)&&!usb_has(&c.interfaces,2));
    d[67]=129;assert(!usb_parse_config(&c,d,sizeof d,3,0)); // conflict after storage
    d[67]=131;d[35]=3;assert(!usb_parse_config(&c,d,sizeof d,3,0)); // missing IAD member
    d[35]=2;d[34]=0;assert(!usb_parse_config(&c,d,sizeof d,3,0)); // late IAD

    uint8_t vendor[256]={5,1,9,2,161,1,117,8,149,1};
    unsigned n=10;
    for(unsigned i=1;i<=24;i++){
        vendor[n++]=133;vendor[n++]=i;vendor[n++]=129;vendor[n++]=2;
    }
    uint8_t xy[]={133,24,9,48,9,49,149,2,129,6,192};
    memcpy(vendor+n,xy,sizeof xy);
    HidLayout l;HidMotion m={0};
    assert(hid_parse(&l,vendor,n+sizeof xy,4)==HID_POINTER&&l.count==1);
    assert(hid_decode(&l,(uint8_t[]){24,17,5,255},4,&m)&&m.x==5&&m.y==-1);
}
static void alternates(void){
    uint8_t tree[]={9,2,45,0,1,1,0,128,50,
        9,4,7,0,0,255,0,0,0,9,4,7,3,0,255,0,0,0,
        9,4,7,1,0,255,0,0,0,9,4,7,2,0,255,0,0,0};
    UsbConfig cfg;
    assert(usb_parse_config(&cfg,tree,sizeof tree,3,0));
    assert(!cfg.function.cls&&usb_has(&cfg.interfaces,7));
    for(unsigned i=0;i<=3;i++)if(i!=2){
        tree[39]=i;
        assert(!usb_parse_config(&cfg,tree,sizeof tree,3,0));
    }
}
// Keep the enclosing length accurate so truncations reach inner records.
static void malformed(void){
    uint8_t tree[]={9,2,0,0,2,1,0,128,50,8,11,0,2,3,0,0,0,
        9,4,0,0,1,3,1,1,0,9,33,17,1,0,1,34,63,0,7,5,129,3,8,0,4,
        9,4,1,0,0,255,0,0,0,9,4,1,1,1,255,0,0,0,7,5,2,1,0,4,1};
    UsbConfig cfg;
    tree[2]=sizeof tree;
    assert(usb_parse_config(&cfg,tree,sizeof tree,3,0));
    for(unsigned n=0;n<sizeof tree;n++){
        tree[2]=n;
        assert(usb_parse_config(&cfg,tree,n,3,0)==(n==51));
    }
    tree[2]=sizeof tree;
    for(unsigned k=0;k<sizeof tree;k++){
        unsigned save=tree[k];
        for(unsigned v=0;v<256;v++){
            tree[k]=v;
            for(unsigned speed=1;speed<=5;speed++){
                int valid=usb_parse_config(&cfg,tree,sizeof tree,speed,0);
                assert(cfg.count<=15);
                if(valid)usb_remaining(&cfg.interfaces,tree);
            }
        }
        tree[k]=save;
    }
    uint8_t report[]={5,1,9,2,161,1,133,1,9,48,9,49,117,8,149,2,129,6,192};
    HidLayout l;HidMotion m={0};
    for(unsigned k=0;k<sizeof report;k++){
        unsigned save=report[k];
        for(unsigned v=0;v<256;v++){
            report[k]=v;
            if(hid_parse(&l,report,sizeof report,64)){
                assert(l.count<=HID_IDS);
                for(unsigned i=0;i<l.count;i++)assert(l.report[i].bytes<=64);
                uint8_t packet[64]={l.report[0].id};
                for(unsigned n=0;n<=64;n++)hid_decode(&l,packet,n,&m);
            }
        }
        report[k]=save;
    }
}
int main(void){
    alternates();malformed();
    composite();
    interfaces();standard();gaming();sparse_ids();
    puts("PASS USB interfaces, intervals, report IDs, packed axes, 16 buttons, wheel and invalid descriptors");
}
