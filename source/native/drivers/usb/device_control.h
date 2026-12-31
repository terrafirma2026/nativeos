// Portable USB 2.0 request engine. The controller owns packet DMA and status stages.
#pragma once
#include "device_queue.h"
#include <string.h>

enum { USB_APPLY_CONFIG=1, USB_APPLY_ALT, USB_APPLY_HALT };
typedef struct {
    UsbDevicePort port;
    UsbDeviceProfile profile;
    UsbDeviceQueue queue[32];
    UsbDeviceEndpoint ep[32]; // IN bits 0..15, OUT bits 16..31
    uint8_t owner[32],alt[16];
    const uint8_t *config;
    UsbSetup setup;
    const uint8_t *reply;
    uint8_t action,other,test;
} UsbFunction;

static inline unsigned usb_word(const uint8_t *p){return p[0]|((unsigned)p[1]<<8);}
static inline unsigned usb_slot(unsigned a){return (a&15)+(a&128?0:16);}
static inline unsigned usb_address(unsigned i){return (i&15)|(i<16?128:0);}
static inline int usb_valid_ep(unsigned a){return !(a&~0x8fu)&&(a&15);}
static inline void usb_notify(UsbFunction *f,enum UsbDeviceEvent e,unsigned k,unsigned v){
    if(f->profile.event)f->profile.event(f->profile.context,e,k,v);
}
// USB 2.0 table 9-14. The upper bits encode additional transactions, not bytes.
static unsigned usb_payload(const uint8_t *p,int high,unsigned limit){
    unsigned t=p[3]&3,w=usb_word(p+4),n=w&2047,m=1+(w>>11),interval=p[6];
    if(!n||!usb_valid_ep(p[2])||!t||m>limit||m>3)return 0;
    if(t==USB_DEVICE_ISO){
        if((p[3]&192)||(p[3]&48)==48)return 0;
    }else if(p[3]&252)return 0;
    if(t==USB_DEVICE_BULK)return (high?w==512:w==8||w==16||w==32||w==64)?w:0;
    if(!interval||((high||t==USB_DEVICE_ISO)&&interval>16))return 0;
    if(!high)return w<=(t==USB_DEVICE_ISO?1023:64)?w:0;
    if(n>1024||(m>1&&interval!=1)||(m==2&&n<513)||(m==3&&n<683))return 0;
    return n*m;
}
// Reserve the largest packet for each endpoint across speeds and alternate settings.
// Interfaces may share an address only across alternate settings of the same interface.
static int usb_tree(const UsbDeviceCaps *c,UsbDescriptor tree,int high,uint16_t *need){
    const uint8_t *p=tree.data;
    if(!p||tree.size<9||p[0]!=9||p[1]!=2||usb_word(p+2)!=tree.size||
       !p[4]||p[4]>16||!p[5]||!(p[7]&128)||(p[7]&31)||((p[7]&32)&&!c->remote_wake))return 0;
    const uint8_t *end=p+tree.size;
    unsigned interfaces=p[4],iface=16,alt=0,left=0,seen=0,used=0,defaults=0,alts[16]={0};
    uint8_t owner[32];
    for(p+=9;p<end;p+=p[0]){
        if(end-p<2||p[0]<2||p[0]>end-p)return 0;
        if(p[1]==4){
            if(p[0]<9||left||p[2]>=interfaces||p[3]>=32)return 0;
            iface=p[2];alt=p[3];left=p[4];seen=0;
            if(alts[iface]&(1u<<p[3]))return 0;
            alts[iface]|=1u<<p[3];
            if(!p[3])defaults|=1u<<iface;
        }else if(p[1]==5){
            if(p[0]<7||!left)return 0;
            unsigned n=usb_payload(p,high,c->transactions);
            unsigned type=p[3]&3;
            int disabled=!alt&&type==USB_DEVICE_ISO&&!usb_word(p+4)&&usb_valid_ep(p[2])&&
                         p[6]&&p[6]<=16&&!(p[3]&192)&&(p[3]&48)!=48;
            if((!n&&!disabled)||n>c->max_bytes||
               (!alt&&((type==USB_DEVICE_ISO&&n)||(type==USB_DEVICE_INTERRUPT&&n>64))))return 0;
            unsigned i=usb_slot(p[2]),bit=1u<<i;
            if(!(((unsigned)c->out<<16|c->in)&bit)||(seen&bit)||
               ((used&bit)&&owner[i]!=iface))return 0;
            seen|=bit;used|=bit;owner[i]=iface;left--;
            if(need[i]<n)need[i]=n;
        }else if(p[1]==1||p[1]==2||p[1]==7)return 0;
    }
    return !left&&defaults==(1u<<interfaces)-1;
}
static int usb_plan(const UsbDeviceCaps *c,const UsbDeviceProfile *p,uint16_t *need){
    if(!p||!p->device||!p->full||!p->count||p->count>255||
       (c->high_speed&&!p->high)||p->device[0]!=18||p->device[1]!=1||
       p->device[7]!=64||!usb_word(p->device+8)||p->device[17]!=p->count)return 0;
    uint8_t values[256]={0};
    for(unsigned k=0;k<p->count;k++){
        if(!usb_tree(c,p->full[k],0,need))return 0;
        const uint8_t *a=p->full[k].data;
        if(values[a[5]]++)return 0;
        if(c->high_speed&&(!usb_tree(c,p->high[k],1,need)||
           a[5]!=p->high[k].data[5]||a[4]!=p->high[k].data[4]))return 0;
    }
    unsigned bytes=0,tx=0;
    for(unsigned i=0;i<32;i++)if(need[i]){
        bytes+=(need[i]+63)&~63u;
        tx+=i<16;
    }
    return tx<=c->tx_fifos&&(!bytes||(p->arena&&!((uintptr_t)p->arena&63)&&bytes<=p->bytes));
}
static const uint8_t *usb_device_config(const UsbFunction *f,unsigned value){
    const UsbDescriptor *list=f->port.high?f->profile.high:f->profile.full;
    for(unsigned i=0;i<f->profile.count;i++)if(list[i].data[5]==value)return list[i].data;
    return 0;
}
static const uint8_t *usb_alt(const uint8_t *cfg,unsigned iface,unsigned alt){
    const uint8_t *end=cfg+usb_word(cfg+2);
    for(const uint8_t *p=cfg+9;p<end;p+=p[0])
        if(p[1]==4&&p[2]==iface&&p[3]==alt)return p;
    return 0;
}
static void usb_select(UsbFunction *f,unsigned iface,unsigned alt){
    const uint8_t *cfg=f->config,*p=usb_alt(cfg,iface,alt);
    f->alt[iface]=alt;
    for(p+=p[0];p<cfg+usb_word(cfg+2)&&p[1]!=4;p+=p[0])if(p[1]==5){
        unsigned i=usb_slot(p[2]);
        f->owner[i]=iface;
        UsbDeviceEndpoint *ep=&f->ep[i];
        ep->type=p[3]&3;ep->interval=p[6];ep->size=usb_word(p+4)&2047;
        ep->transactions=1+(usb_word(p+4)>>11);
        ep->payload=ep->size*ep->transactions;
    }
}
static int usb_request(UsbFunction *f,uint8_t *data){
    UsbSetup *s=&f->setup;
    unsigned v=s->value,x=s->index,n=s->length,r=s->type|(s->request<<8);
    UsbDevicePort *d=&f->port;
    UsbDeviceProfile *p=&f->profile;
    int iface=f->config&&x<f->config[4];
    UsbDeviceEndpoint *ep=&f->ep[usb_slot(x)];
    int active=usb_valid_ep(x)&&ep->size;
    f->action=f->other=f->test=0;f->reply=data;
    switch(r){
    case 0x0680: // GET_DESCRIPTOR
        if(!n)return -1;
        if(v==0x100&&!x){f->reply=p->device;return 18;}
        if(v==0x600&&!x&&d->caps.high_speed){
            memcpy(data,p->device,8);data[0]=10;data[1]=6;data[8]=p->count;data[9]=0;
            return 10;
        }
        if((v>>8)==2||(v>>8)==7){
            f->other=(v>>8)==7;
            if(x||(v&255)>=p->count||(f->other&&!d->caps.high_speed))return -1;
            UsbDescriptor tree=(d->high!=f->other?p->high:p->full)[v&255];
            f->reply=tree.data;return tree.size;
        }
        if((v>>8)==1||(v>>8)==6)return -1;
        break; // strings or function-defined descriptors
    case 0x0681: // interface class descriptor
        if(!iface||!n)return -1;
        break;
    case 0x0700: // optional SET_DESCRIPTOR, function owns writable descriptors
        if(!d->address||!n||(v>>8)<1||(v>>8)>3||((v>>8)!=3&&x))return -1;
        break;
    case 0x0c82: // SYNCH_FRAME needs the function's pattern start frame
        if(!active||ep->type!=USB_DEVICE_ISO||v||n!=2)return -1;
        break;
    case 0x0500:
        if(v>127||x||n||d->configured)return -1;
        d->address=v;return 0;
    case 0x0900:
        if(!d->address||x||n||(v&&!usb_device_config(f,v)))return -1;
        f->action=USB_APPLY_CONFIG;return 0;
    case 0x0880:
        if(!d->address||v||x||n!=1)return -1;
        data[0]=d->configured;return 1;
    case 0x0080:case 0x0081:case 0x0082:
        if(!d->address||v||n!=2||(r==128&&x)||(r==129&&!iface)||(r==130&&x&&x!=128&&!active))return -1;
        data[0]=r==128?((f->config?f->config:p->full[0].data)[7]>>6&1)|(d->wakeup<<1):
                r==130&&active?ep->halted:0;
        data[1]=0;return 2;
    case 0x0100:case 0x0300:
        if(s->request==3&&v==2&&d->high&&!n&&!(x&255)&&(x>>8)>=1&&(x>>8)<=5){
            f->test=x>>8;return 0; // controller enters test mode after IN status
        }
        if(v!=1||x||n||!f->config||!(f->config[7]&32))return -1;
        d->wakeup=s->request==3;return 0;
    case 0x0102:case 0x0302:
        if(v||n||!active||ep->type==USB_DEVICE_ISO)return -1;
        f->action=USB_APPLY_HALT;return 0;
    case 0x0a81:
        if(!iface||v||n!=1)return -1;
        data[0]=f->alt[x];return 1;
    case 0x0b01:
        if(!iface||n||!usb_alt(f->config,x,v))return -1;
        f->action=USB_APPLY_ALT;return 0;
    default:
        if(!(s->type&0x60))return -1;
    }
    if(!p->control||(s->type&0x60)==0x60||(!(s->type&128)&&n>d->caps.max_control))return -1;
    unsigned cap=n<d->caps.max_control?n:d->caps.max_control;
    int result=p->control(p->context,s,data,cap);
    if(r==0x0c82&&(result!=2||usb_word(data)>2047))return -1;
    return result<0||(unsigned)result>cap||(!(s->type&128)&&result)?-1:result;
}
