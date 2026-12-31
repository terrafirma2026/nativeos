// Inspect configuration zero. Keep each interface's endpoints
// together. A receiver may expose a boot keyboard and a separate pointer.
#ifndef NATIVE_USB_CONFIG_H
#define NATIVE_USB_CONFIG_H
#include <stdint.h>
#include "transfer.h"
#include "route.h"
#include "audio_format.h"
enum { USB_AUDIO=1, USB_HID=3, USB_STORAGE=8, USB_HUB=9 };
enum { USB_HID_CANDIDATES=15 };
static int usb_interval(unsigned speed,unsigned b,unsigned *exp){
    if(!b||b>255||!speed||speed>5)return 0;
    if(speed<3){
        *exp=3;
        while(b>1){b>>=1;(*exp)++;}
    }else{
        if(b>16)return 0;
        *exp=b-1;
    }
    return 1;
}
// Decode one endpoint and its adjacent SuperSpeed companion. A zero
// payload is an inactive isochronous endpoint in the default alternate.
typedef struct {unsigned packet,burst,mult,payload,interval;} UsbEndpointPlan;
static inline int usb_endpoint_plan(UsbEndpointPlan *plan,const uint8_t *p,unsigned n,unsigned speed,unsigned alt){
    if(n<7||p[0]<7||p[0]>n||p[1]!=5||!usb_valid_ep(p[2])||!speed||speed>5||alt>255)return 0;
    unsigned kind=p[3]&3,w=usb_word(p+4);
    *plan=(UsbEndpointPlan){.packet=w&2047};
    if(speed<=3){
        int bytes=usb_payload(p,speed==3,alt,3);
        if(bytes<0||(speed==2&&(kind!=USB_PIPE_INTERRUPT||bytes>8)))return 0;
        if(!bytes)return 1; // inactive alternate
        plan->payload=bytes;
        plan->burst=w>>11;
    }else{
        if(n-p[0]<6||!kind||w>1024)return 0;
        const uint8_t *c=p+p[0];
        if(c[0]!=6||c[1]!=48||c[2]>15)return 0;
        plan->burst=c[2];
        unsigned bytes=usb_word(c+4);
        if(kind==USB_PIPE_BULK){
            if(w!=1024||p[3]!=2||c[3]>16||bytes)return 0;
            plan->payload=w;
        }else{
            if(!p[6]||p[6]>16)return 0;
            if(kind==USB_PIPE_ISO){
                if((p[3]&192)||(p[3]&48)==48||c[3]>2)return 0;
                if(!alt)return !w&&!bytes&&!c[2]&&!c[3];
                plan->mult=c[3];
            }else if(p[3]!=3||c[3]||(!alt&&(w>64||c[2])))return 0;
            if(!bytes||bytes>w*(c[2]+1)*(plan->mult+1))return 0;
            plan->payload=bytes;
        }
    }
    if(kind==USB_PIPE_ISO)plan->interval=p[6]-1+(speed==1?3:0);
    if(kind==USB_PIPE_INTERRUPT&&!usb_interval(speed,p[6],&plan->interval))return 0;
    return plan->interval<=15;
}
#include "interfaces.h"
typedef struct {
    uint16_t bytes,out_bytes,descriptor,in_offset,out_offset;
    uint8_t number,cls,protocol,in,out,interval;
} UsbInterface;
typedef struct {
    UsbInterface function,hid[USB_HID_CANDIDATES];
    AudioFormat audio[2];
    unsigned count,control;
    UsbInterfaces interfaces;
} UsbConfig;
// Consume one complete alternate at a time. Keep endpoint ownership
// across the whole configuration, including functions we do not drive.
typedef struct {
    UsbInterfaces defaults,present,group,idle;
    uint16_t owner[32];
    uint8_t highest[256];
    unsigned control,count,hub;
} UsbWalk;
static int usb_alternate(UsbWalk *w,UsbConfig *cfg,const uint8_t *a,unsigned n,
                         unsigned *offset,unsigned speed){
    const uint8_t *b=a+*offset;
    if(b[0]<9||b[4]>30)return 0;
    unsigned id=b[2],alt=b[3],left=b[4],seen=0;
    if(!alt){
        if(usb_has(&w->defaults,id))return 0;
        usb_mark(&w->defaults,id);w->count++;
    }else if(alt>w->highest[id])w->highest[id]=alt;
    else{
        // Increasing alternates need no rescan. Allow out-of-order ones
        // only when the interface/alternate pair is new.
        if(alt==w->highest[id])return 0;
        for(unsigned k=9;k<*offset;k+=a[k])
            if(a[k+1]==4&&a[k+2]==id&&a[k+3]==alt)return 0;
    }
    usb_mark(&w->present,id);
    UsbInterface f={.number=id,.cls=b[5],.protocol=b[7]};
    int hid=f.cls==USB_HID&&!alt&&(!b[6]||(b[6]==1&&(b[7]==1||b[7]==2)));
    int bot=f.cls==USB_STORAGE&&!alt&&b[6]==6&&b[7]==80;
    int hub=f.cls==USB_HUB;
    if(hub)w->hub=1;
    if(hid&&!b[6])f.protocol=0;
    int audio=f.cls==USB_AUDIO&&!b[7];
    if(audio&&b[6]==1&&!alt){w->control=1;cfg->control=id;}
    if(audio&&b[6]==2&&!alt&&!left)usb_mark(&w->idle,id);
    int pcm=audio&&b[6]==2&&alt&&left==1;
    AudioAlt desc={0};
    unsigned i=*offset+b[0];
    while(i<n){
        const uint8_t *p=a+i;
        if(n-i<2||p[0]<2||p[0]>n-i)return 0;
        if(p[1]==4||p[1]==11)break;
        if(p[1]==1||p[1]==2||p[1]==48||p[1]==49)return 0;
        if(pcm&&!ua_desc(&desc,p))pcm=0;
        if(hid&&p[1]==33){
            if(p[0]<6||p[5]>(p[0]-6)/3)return 0;
            for(unsigned j=6;j<6u+3u*p[5];j+=3)
                if(p[j]==34)f.descriptor=usb_word(p+j+1);
        }
        if(p[1]==5){
            UsbEndpointPlan plan;
            if(!left||!usb_endpoint_plan(&plan,p,n-i,speed,alt))return 0;
            unsigned ep=usb_dci(p[2]);
            if((seen&(1u<<ep))||(w->owner[ep]&&w->owner[ep]!=id+1))return 0;
            w->owner[ep]=id+1;seen|=1u<<ep;left--;
            if(!alt&&(bot||hub||hid)&&(p[3]&3)==(bot?USB_PIPE_BULK:USB_PIPE_INTERRUPT)){
                if((ep&1)&&!f.in){
                    f.in=ep;f.in_offset=i;f.bytes=plan.packet;f.interval=plan.interval;
                }else if(!(ep&1)&&bot&&!f.out){
                    f.out=ep;f.out_offset=i;f.out_bytes=plan.packet;
                }
            }
            if(speed>=4)i+=6;
        }
        i+=p[0];
    }
    if(left)return 0;
    *offset=i;
    if(pcm)ua_candidate(cfg->audio,desc,b,speed);
    if(!f.in)return 1;
    if(hub||(bot&&f.out&&!cfg->function.cls))cfg->function=f;
    if(hid&&f.bytes>=(f.protocol==1?8:3)&&(f.protocol||f.descriptor))
        cfg->hid[cfg->count++]=f; // at most 15 distinct IN addresses
    return 1;
}
// Success means the complete tree is valid. A zero class leaves the
// interfaces available to a registered driver.
static int usb_parse_config(UsbConfig *cfg,const uint8_t *a,unsigned n,unsigned speed,unsigned route){
    *cfg=(UsbConfig){0};
    if(!a||!speed||speed>5||n<18||n>4096||a[0]!=9||a[1]!=2||usb_word(a+2)!=n||
       !a[4]||!a[5]||!(a[7]&128)||(a[7]&31))return 0;
    UsbWalk w={0};
    for(unsigned i=9;i<n;){
        const uint8_t *p=a+i;
        if(n-i<2||p[0]<2||p[0]>n-i)return 0;
        if(p[1]==4){
            if(!usb_alternate(&w,cfg,a,n,&i,speed))return 0;
            continue;
        }
        if(p[1]==11){
            if(p[0]!=8||!p[3]||p[2]+p[3]>256)return 0;
            for(unsigned k=p[2];k<(unsigned)p[2]+p[3];k++){
                if(usb_has(&w.group,k)||usb_has(&w.present,k))return 0;
                usb_mark(&w.group,k);
            }
        }else if(p[1]<=5||p[1]==48||p[1]==49)return 0;
        i+=p[0];
    }
    if(w.count!=a[4])return 0;
    for(unsigned i=0;i<8;i++)if((w.present.bits[i]|w.group.bits[i])!=w.defaults.bits[i])return 0;
    if(w.hub&&(cfg->function.cls!=USB_HUB||speed==2||usb_depth(route)>=USB_HOPS))return 0;
    AudioFormat *f=cfg->audio;
    for(unsigned i=0;i<2;i++)if(!w.control||!usb_has(&w.idle,f[i].iface))f[i]=(AudioFormat){0};
    if(f[0].alt&&f[1].alt&&f[0].iface==f[1].iface)f[0]=f[1]=(AudioFormat){0};
    if(!cfg->function.cls&&(f[0].alt||f[1].alt))cfg->function.cls=USB_AUDIO;
    if(!cfg->function.cls&&cfg->count)cfg->function.cls=USB_HID;
    cfg->interfaces=w.present;
    return 1;
}
#endif
