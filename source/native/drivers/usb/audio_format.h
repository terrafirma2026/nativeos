// USB Audio Class 1, Type I PCM. Only accept alternates we can clock
// without an implicit or explicit feedback endpoint.
#ifndef NATIVE_USB_AUDIO_FORMAT_H
#define NATIVE_USB_AUDIO_FORMAT_H
#include "transfer.h"
typedef struct {
    unsigned iface,alt,address,ep,channels,packet,set_rate;
} AudioFormat;
static unsigned ua_rate(const uint8_t *p){
    return p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16;
}
// The generic walker checks each descriptor span before dispatch. Keep
// class-specific descriptors scoped to their own alternate setting.
typedef struct {const uint8_t *general,*format,*ep,*control;} AudioAlt;
static int ua_desc(AudioAlt *a,const uint8_t *d){
    const uint8_t **field=0;
    if(d[1]==5)field=&a->ep;
    else if(d[1]==0x24&&d[0]>=3){
        if(d[2]==1)field=&a->general;
        if(d[2]==2)field=&a->format;
    }else if(d[1]==0x25&&d[0]>=3&&d[2]==1)field=&a->control;
    if(!field)return 1;
    if(*field)return 0;
    *field=d;return 1;
}
static void ua_candidate(AudioFormat fmt[2],AudioAlt a,const uint8_t *iface,unsigned speed){
    const uint8_t *g=a.general,*d=a.format,*e=a.ep;
    if((speed!=1&&speed!=3)||!g||g[0]<7||!g[3]||g[5]!=1||g[6])return;
    if(!d||d[0]<8||d[3]!=1||!d[4]||d[4]>2||d[5]!=2||d[6]!=16)return;
    if(!e||e[0]<9||e[8])return;
    int payload=usb_payload(e,speed==3,iface[3],1);
    if(payload<=0)return;
    unsigned in=e[2]>>7,bytes=(unsigned)payload;
    // One packet per millisecond. Capture accepts variable packet sizes.
    if(e[3]!=13&&e[3]!=(in?5u:9u))return;
    if(e[6]!=(speed==1?1:4)||bytes<96u*d[4]||bytes>256)return;
    unsigned count=d[7],rate=0;
    if(d[0]<8+3*(count?count:2))return;
    if(!count)rate=ua_rate(d+8)<=48000&&ua_rate(d+11)>=48000;
    for(unsigned j=0;j<count;j++)if(ua_rate(d+8+3*j)==48000)rate=1;
    if(!a.control||a.control[0]<7)return;
    if(!in&&(a.control[3]&128)&&bytes!=96u*d[4])return;
    unsigned frequency=a.control[3]&1;
    if(!rate||(count!=1&&!frequency))return;
    if(fmt[in].alt&&fmt[in].channels>=d[4])return;
    fmt[in]=(AudioFormat){iface[2],iface[3],e[2],usb_dci(e[2]),d[4],bytes,frequency};
}
#endif
