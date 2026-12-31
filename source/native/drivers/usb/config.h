// One bounded walk of configuration zero. Keep each interface's endpoints
// together. A receiver may expose a boot keyboard and a separate pointer.
#ifndef NATIVE_USB_CONFIG_H
#define NATIVE_USB_CONFIG_H
#include <stdint.h>
#include "transfer.h"
#include "route.h"
#include "audio_format.h"
enum { USB_AUDIO=1, USB_HID=3, USB_STORAGE=8, USB_HUB=9 };
enum { USB_HID_CANDIDATES=8 };
typedef struct {
    uint16_t bytes,out_bytes,descriptor;
    uint8_t number,cls,protocol,in,out,interval;
} UsbInterface;
typedef struct {
    UsbInterface function,hid[USB_HID_CANDIDATES];
    AudioFormat audio[2];
    unsigned count;
} UsbConfig;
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
// xHCI speed IDs 1, 2 and 3 select full, low and high speed respectively.
// The active class matcher consumes only alternate zero. Larger periodic
// payloads must be selected explicitly through an alternate setting.
static inline unsigned usb_host_payload(const uint8_t *p,unsigned speed,unsigned alt){
    if(!speed||speed>3)return 0;
    int bytes=usb_payload(p,speed==3,alt,3);
    if(bytes<=0||(speed==2&&((p[3]&3)!=USB_PIPE_INTERRUPT||bytes>8)))return 0;
    return (unsigned)bytes;
}
static int usb_config(UsbConfig *cfg,const uint8_t *a,unsigned n,unsigned speed,unsigned route){
    *cfg=(UsbConfig){0};
    if(n<18||n>4096||a[0]!=9||a[1]!=2||!a[5]||n!=(a[2]|(unsigned)a[3]<<8))return 0;
    unsigned ac=0,idle[8]={0};
    for(unsigned i=9;i<n;){
        if(n-i<9||a[i+1]!=4){
            if(n-i<2||a[i]<2||a[i]>n-i||a[i+1]==4)return 0;
            i+=a[i];continue;
        }
        const uint8_t *b=a+i;
        if(b[0]<9||b[0]>n-i)return 0;
        UsbInterface f={.number=b[2],.cls=b[5],.protocol=b[7]};
        const uint8_t *iface=b;
        AudioAlt alt={0};
        int audio=f.cls==USB_AUDIO&&!f.protocol;
        if(audio&&b[6]==1&&!b[3])ac=1;
        int stream=audio&&b[6]==2;
        unsigned bit=1u<<(f.number&31);
        if(stream&&!b[3]&&!b[4])idle[f.number>>5]|=bit;
        stream=stream&&b[3]&&b[4]==1&&(idle[f.number>>5]&bit);
        int hid=f.cls==USB_HID&&(!b[6]||(b[6]==1&&(b[7]==1||b[7]==2)));
        int active=!b[3]&&(hid||(f.cls==USB_STORAGE&&b[6]==6&&b[7]==80)||(f.cls==USB_HUB&&speed!=2&&usb_depth(route)<USB_HOPS));
        if(hid&&!b[6])f.protocol=0;
        i+=b[0];
        while(i<n){
            if(n-i<2||a[i]<2||a[i]>n-i)return 0;
            if(a[i+1]==4)break;
            b=a+i;i+=b[0];
            if(stream&&!ua_desc(&alt,b))stream=0;
            if(!active)continue;
            if(hid&&b[1]==0x21&&b[0]>=6){
                if(b[5]>(b[0]-6)/3)return 0;
                for(unsigned j=6;j<6u+3u*b[5];j+=3)
                    if(b[j]==0x22)f.descriptor=b[j+1]|(unsigned)b[j+2]<<8;
            }
            if(b[1]!=5)continue;
            if(b[0]<7)return 0;
            if((b[3]&3)!=(f.cls==USB_STORAGE?2:3))continue;
            unsigned ep=usb_dci(b[2]),bytes=speed<=3?usb_host_payload(b,speed,0):usb_word(b+4);
            if(ep<2||(b[2]&0x70)||!bytes||bytes>1024)return 0;
            if((ep&1)&&!f.in){
                unsigned exp=0;
                if(f.cls!=USB_STORAGE&&!usb_interval(speed,b[6],&exp))return 0;
                f.in=ep;f.bytes=bytes;f.interval=exp;
            }else if(!(ep&1)&&f.cls==USB_STORAGE){f.out=ep;f.out_bytes=bytes;}
        }
        if(stream)ua_candidate(cfg->audio,alt,iface,speed);
        if(!active||!f.in)continue;
        if(!hid){
            if(!cfg->count&&(f.cls!=USB_STORAGE||f.out)){cfg->function=f;return 1;}
        }else if(f.bytes>=(f.protocol==1?8:3)&&(f.protocol||f.descriptor)&&cfg->count<USB_HID_CANDIDATES){
            cfg->hid[cfg->count++]=f;
        }
    }
    AudioFormat *f=cfg->audio;
    if(ac&&(f[0].alt||f[1].alt)&&!(f[0].alt&&f[1].alt&&f[0].iface==f[1].iface)){
        cfg->function.cls=USB_AUDIO;return 1;
    }
    if(!cfg->count)return 0;
    cfg->function.cls=USB_HID;
    return 1;
}
#endif
