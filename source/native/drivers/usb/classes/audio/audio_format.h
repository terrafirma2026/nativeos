// USB Audio Class 1, Type I PCM. Only accept alternates we can clock
// without an implicit or explicit feedback endpoint.
#ifndef NATIVE_USB_AUDIO_FORMAT_H
#define NATIVE_USB_AUDIO_FORMAT_H
#include "../../transfer.h"
typedef struct {
    uint8_t iface,alt,address,ep,channels,set_rate;
    uint16_t packet;
} AudioFormat;
static unsigned ua_rate(const uint8_t *p){
    return usb_word(p)|(unsigned)p[2]<<16;
}
static int ua_48k(const uint8_t *d,unsigned set_rate){
    unsigned n=d[7];
    if(n!=1&&!set_rate)return 0;
    if(!n)return d[0]>=14&&ua_rate(d+8)<=48000&&ua_rate(d+11)>=48000;
    if(d[0]<8+3*n)return 0;
    for(unsigned i=0;i<n;i++)if(ua_rate(d+8+3*i)==48000)return 1;
    return 0;
}
// The generic walker checks each descriptor span before dispatch. Keep
// class-specific descriptors scoped to their own alternate setting.
typedef struct {const uint8_t *general,*format,*ep,*control;} AudioAlt;
static int ua_desc(AudioAlt *a,const uint8_t *d){
    const uint8_t **field;
    if(d[1]==5)field=&a->ep;
    else if(d[1]!=0x24&&d[1]!=0x25)return 1;
    else if(d[0]<3)return 0;
    else if(d[2]==1)field=d[1]==0x24?&a->general:&a->control;
    else if(d[1]==0x24&&d[2]==2)field=&a->format;
    else return 1;
    if(*field)return 0;
    *field=d;return 1;
}
static void ua_candidate(AudioFormat fmt[2],AudioAlt a,const uint8_t *iface,unsigned speed){
    const uint8_t *g=a.general,*d=a.format,*e=a.ep,*c=a.control;
    if((speed!=1&&speed!=3)||!g||g[0]<7||!g[3]||usb_word(g+5)!=1)return;
    if(!d||d[0]<8||d[3]!=1||!d[4]||d[4]>2||d[5]!=2||d[6]!=16)return;
    if(!e||e[0]<9||e[8]||!c||c[0]<7)return;
    // The walker validated the endpoint. The raw packet limit also
    // excludes high-bandwidth multipliers. One packet per millisecond.
    unsigned in=e[2]>>7,bytes=usb_word(e+4),need=96u*d[4],set_rate=c[3]&1;
    AudioFormat *best=fmt+in;
    if(best->channels>=d[4])return;
    if(e[3]!=13&&e[3]!=(in?5u:9u))return;
    if(e[6]!=(speed==1?1:4)||bytes<need||bytes>256)return;
    if(!in&&(c[3]&128)&&bytes!=need)return;
    if(!ua_48k(d,set_rate))return;
    *best=(AudioFormat){iface[2],iface[3],e[2],usb_dci(e[2]),d[4],set_rate,bytes};
}
#endif
