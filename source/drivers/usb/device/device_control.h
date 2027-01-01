// Portable USB 2.0 request engine. The controller owns packet DMA and status stages.
#pragma once
#include "device.h"
#include "../interfaces.h"
#include <string.h>

enum { USB_APPLY_CONFIG=1, USB_APPLY_ALT, USB_APPLY_HALT };
typedef struct {
    UsbDevicePort port;
    UsbDeviceProfile profile;
    UsbQueue queue[32];
    UsbDispatch returns;
    UsbDeviceEndpoint ep[32]; // IN bits 0..15, OUT bits 16..31
    unsigned endpoints[16]; // active directions per interface, in controller bit order
    uint8_t alt[16];
    const uint8_t *config,*target; // keep a validated selection across asynchronous stops
    UsbSetup setup;
    const uint8_t *reply;
    uint8_t action,other,test;
    uint8_t identity[18]; // optional EP0 profile, valid for this controller only
} UsbFunction;

// No automatic function without an explicit board identity. Only EP0 is
// present, so the host can read descriptors without claiming a data pipe.
static inline void usb_identity_start(UsbFunction *f,unsigned vid,unsigned pid){
    if(!vid||vid>=65535||pid>65535)return;
    static const uint8_t cfg[]={9,2,18,0,1,1,0,0xc0,0,9,4,0,0,0,0xff,0,0,0};
    static const UsbDescriptor tree={cfg,sizeof cfg};
    uint8_t id[]={18,1,0,2,0,0,0,64,vid,vid>>8,pid,pid>>8,0,1,0,0,0,1};
    memcpy(f->identity,id,sizeof id);
    UsbDeviceProfile profile={.device=f->identity,.full=&tree,.high=&tree,.count=1};
    if(f->port.configure(&profile))f->port.connect(1);
}
static inline unsigned usb_slot(unsigned a){return (a&15)+(a&128?0:16);}
static inline unsigned usb_address(unsigned i){return (i&15)|(i<16?128:0);}
static inline void usb_notify(UsbFunction *f,enum UsbDeviceEvent e,unsigned k,unsigned v){
    if(f->profile.event)f->profile.event(f->profile.context,e,k,v);
}
// USB 2.0 remote resume requires host permission and five ms of idle.
static inline int usb_can_resume(const UsbDevicePort *p,uint64_t elapsed,uint64_t hz){
    return p->connected&&p->suspended&&p->wakeup&&elapsed>=(hz+199)/200;
}
// The host chooses OUT length. Reserve complete receive packets and one
// service interval for periodic transfers. Direct submits use the arena.
static inline int usb_device_accept(UsbFunction *f,unsigned i,UsbTransfer *r,unsigned bytes){
    UsbDeviceEndpoint *ep=&f->ep[i];
    const UsbDeviceCaps *caps=&f->port.caps;
    UsbQueue *q=&f->queue[i];
    if(ep->halted||!ep->size||bytes>caps->max_bytes||bytes>caps->max_packets*ep->size||
       (i>=16&&(!bytes||bytes%ep->size))||(bytes>ep->payload&&(!r||ep->type!=USB_PIPE_BULK)))return 0;
    if(!r)return !ep->busy&&!q->first;
    return (!ep->busy||q->head)&&usb_queue_push(q,r);
}
// Reserve the largest packet for each endpoint across speeds and alternate settings.
// Interfaces may share an address only across alternate settings of the same interface.
static int usb_tree(const UsbDeviceCaps *c,UsbDescriptor tree,int high,uint16_t *need){
    const uint8_t *p=tree.data;
    if(!usb_config_header(p,tree.size)||p[4]>16||((p[7]&32)&&!c->remote_wake))return 0;
    const uint8_t *end=p+tree.size;
    unsigned available=(unsigned)c->out<<16|c->in;
    unsigned interfaces=p[4],iface=0,alt=0,left=0,seen=0,defaults=0,alts[16]={0};
    uint8_t owner[32]={0}; // interface number + 1, zero if unclaimed
    unsigned types=1u<<USB_PIPE_CONTROL;
    for(p+=9;p<end;p+=p[0]){
        if(end-p<2||p[0]<2||p[0]>end-p)return 0;
        if(p[1]==4){
            if(p[0]<9||left||p[2]>=interfaces||p[3]>=32)return 0;
            iface=p[2];alt=p[3];left=p[4];seen=0;
            if(alts[iface]&(1u<<alt))return 0;
            alts[iface]|=1u<<alt;
            if(!alt)defaults|=1u<<iface;
        }else if(p[1]==5){
            if(p[0]<7||!left)return 0;
            unsigned type=p[3]&3,limit=c->transactions;
            if(type==USB_PIPE_ISO){
                if(c->iso_interval&&p[6]>c->iso_interval)return 0;
                if(c->iso_transactions)limit=c->iso_transactions;
            }
            int n=usb_payload(p,high,alt,limit);
            if(n<0||(unsigned)n>c->max_bytes||!(c->types&(1u<<type)))return 0;
            if(n)types|=1u<<type;
            unsigned i=usb_slot(p[2]),bit=1u<<i;
            if(!(available&bit)||(seen&bit)||(owner[i]&&owner[i]!=iface+1))return 0;
            seen|=bit;owner[i]=iface+1;left--;
            if(need[i]<n)need[i]=n;
        }else if(p[1]==1||p[1]==2||p[1]==7)return 0;
    }
    return !left&&defaults==(1u<<interfaces)-1?types:0;
}
// Return the union of active transfer types across speeds and alternates.
// EP0 keeps a valid control-only profile distinct from an invalid profile.
static unsigned usb_requirements(const UsbDeviceCaps *c,const UsbDeviceProfile *p,uint16_t *need){
    if(!p||!p->device||!p->full||!p->count||p->count>255||
       (c->high_speed&&!p->high)||p->device[0]!=18||p->device[1]!=1||
       p->device[7]!=64||!usb_word(p->device+8)||p->device[17]!=p->count)return 0;
    UsbInterfaces values={0};
    unsigned types=0;
    for(unsigned k=0;k<p->count;k++){
        unsigned full=usb_tree(c,p->full[k],0,need);
        if(!full)return 0;
        types|=full;
        const uint8_t *a=p->full[k].data;
        if(usb_has(&values,a[5]))return 0;
        usb_mark(&values,a[5]);
        if(!c->high_speed)continue;
        unsigned high=usb_tree(c,p->high[k],1,need);
        if(!high||a[5]!=p->high[k].data[5]||a[4]!=p->high[k].data[4])return 0;
        types|=high;
    }
    return types;
}
// Controllers share the same aligned arena layout. Keep raw payloads
// until FIFO capacity checks have used them.
static unsigned usb_arena_bytes(const uint16_t *need){
    unsigned bytes=0;
    for(unsigned i=1;i<32;i++)bytes+=(need[i]+63)&~63u;
    return bytes;
}
static void usb_bind_profile(UsbFunction *f,const UsbDeviceProfile *p,const uint16_t *need){
    f->profile=*p;
    unsigned offset=0;
    for(unsigned i=1;i<32;i++){
        f->ep[i]=(UsbDeviceEndpoint){0};
        if(!need[i])continue;
        f->ep[i].data=p->arena+offset;
        offset+=(need[i]+63)&~63u;
    }
}
static unsigned usb_affected(const UsbFunction *f,unsigned mask){
    return f->action==USB_APPLY_CONFIG?mask:
           f->action==USB_APPLY_ALT?f->endpoints[f->setup.index]:1u<<usb_slot(f->setup.index);
}
static int usb_decode_setup(UsbFunction *f,const uint8_t *p){
    f->setup=(UsbSetup){p[0],p[1],usb_word(p+2),usb_word(p+4),usb_word(p+6)};
    if((p[0]&128)||!f->setup.length)return 0;
    if((!(p[0]&0x60)&&p[1]!=7)||!f->profile.control||f->setup.length>f->port.caps.max_control)return -1;
    return f->setup.length;
}
static const uint8_t *usb_device_config(const UsbFunction *f,unsigned value){
    const UsbDescriptor *list=f->port.high?f->profile.high:f->profile.full;
    for(unsigned i=0;i<f->profile.count;i++)if(list[i].data[5]==value)return list[i].data;
    return 0;
}
// A new configuration opens all defaults in one pass. SET_INTERFACE starts
// at the requested alternate and leaves every other interface untouched.
static unsigned usb_select(UsbFunction *f){
    int all=f->action==USB_APPLY_CONFIG;
    if(all){
        f->port.configured=f->setup.value;f->port.wakeup=0;
        f->config=f->target;
        if(!f->config)return 0;
    }
    unsigned opened=0,*mask=0;
    const uint8_t *end=f->config+usb_word(f->config+2);
    for(const uint8_t *p=f->target;p<end;p+=p[0]){
        if(p[1]==4){
            if(!all&&p!=f->target)break;
            if(all&&p[3]){mask=0;continue;}
            mask=&f->endpoints[p[2]];
            *mask=0;f->alt[p[2]]=p[3];
            continue;
        }
        if(p[1]!=5||!mask)continue;
        unsigned i=usb_slot(p[2]),w=usb_word(p+4);
        if(!w)continue; // inactive ISO endpoint
        *mask|=1u<<i;opened|=1u<<i;
        UsbDeviceEndpoint *ep=&f->ep[i];
        ep->type=p[3]&3;ep->interval=p[6];ep->size=w&2047;
        ep->transactions=1+(w>>11);
        ep->payload=ep->size*ep->transactions;
    }
    return opened;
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
        if(!active||ep->type!=USB_PIPE_ISO||v||n!=2)return -1;
        break;
    case 0x0500:
        if(v>127||x||n||d->configured)return -1;
        d->address=v;return 0;
    case 0x0900:
        if(!d->address||x||n)return -1;
        f->target=v?usb_device_config(f,v):0;
        if(v&&!f->target)return -1;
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
        if(v||n||!active||ep->type==USB_PIPE_ISO)return -1;
        f->action=USB_APPLY_HALT;return 0;
    case 0x0a81:
        if(!iface||v||n!=1)return -1;
        data[0]=f->alt[x];return 1;
    case 0x0b01:
        if(!iface||n)return -1;
        f->target=usb_alt(f->config,x,v);
        if(!f->target)return -1;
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
