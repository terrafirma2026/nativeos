#ifndef NATIVE_GPU_EDID_H
#define NATIVE_GPU_EDID_H
#include "timing.h"

// EDID 1.x detailed timings and CTA-861 video data blocks. Never synthesize
// a porch or clock from just a width, height and approximate refresh.
typedef struct {
    GpuTimings *list;
    unsigned width,height,rate,ambiguous;
} EdidModes;

static __attribute__((cold)) void edid_add(EdidModes *m,GpuTiming t){
    unsigned rate=timing_millihz(&t);
    if(rate<20000||rate>1000000)return;
    if(t.width==m->width&&t.height==m->height){
        if(m->rate&&m->rate!=rate)m->ambiguous=1;
        m->rate=rate;
    }
    GpuTimings *list=m->list;
    if(list->count==sizeof list->mode/sizeof list->mode[0])return;
    for(unsigned i=0;i<list->count;i++)
        if(!__builtin_memcmp(list->mode+i,&t,sizeof t))return;
    list->mode[list->count++]=t;
}

static __attribute__((cold)) void edid_detailed(EdidModes *m,const uint8_t *d){
    unsigned clock=d[0]+256u*d[1];
    // Progressive, non-stereo, separate digital sync with explicit H/V
    // polarity. Borders and composite sync have no GpuTiming equivalent.
    if(!clock||d[15]||d[16]||(d[17]&0xf9)!=0x18)return;
    unsigned w=d[2]+((d[4]&0xf0)<<4),h=d[5]+((d[7]&0xf0)<<4);
    unsigned xb=d[3]+((d[4]&15)<<8),yb=d[6]+((d[7]&15)<<8);
    unsigned xf=d[8]+((d[11]&0xc0)<<2),xs=d[9]+((d[11]&0x30)<<4);
    unsigned yf=(d[10]>>4)+((d[11]&12)<<2),ys=(d[10]&15)+((d[11]&3)<<4);
    if(!w||!h||!xf||!yf||!xs||!ys||xf+xs>=xb||yf+ys>=yb)return;
    edid_add(m,(GpuTiming){w,h,clock*10,w+xb,w+xf,w+xf+xs,
                           h+yb,h+yf,h+yf+ys,(d[17]>>1)&3});
}

// CTA-861 progressive RGB timings by Video Identification Code. The
// second code, when present, differs only in picture aspect ratio.
// Stereo, interlaced, pixel-repeated and YCbCr 4:2:0-only codes are omitted.
static __attribute__((cold)) void edid_video(EdidModes *m,unsigned vic){
    // Group clocks sharing an exact raster. No porch inference or
    // rounding of fractional rates, including the two 4096-wide variants.
    static const struct Raster {
        uint16_t width,height,htotal,hs,he,vtotal,vs,ve,flags;
        struct __attribute__((packed)) {uint8_t code,alias;uint32_t khz;} rate[3];
    } formats[]={
        { 640, 480, 800, 656, 752, 525, 490, 492,0,{{1,0,25175}}},
        { 720, 480, 858, 736, 798, 525, 489, 495,0,{{2,3,27000},{48,49,54000},{56,57,108000}}},
        { 720, 576, 864, 732, 796, 625, 581, 586,0,{{17,18,27000},{42,43,54000},{52,53,108000}}},
        {1280, 720,1650,1390,1430, 750, 725, 730,3,{{4,69,74250},{47,71,148500}}},
        {1280, 720,1980,1720,1760, 750, 725, 730,3,{{19,68,74250},{41,70,148500}}},
        {1280, 720,3300,3040,3080, 750, 725, 730,3,{{60,65,59400},{62,67,74250}}},
        {1280, 720,3960,3700,3740, 750, 725, 730,3,{{61,66,74250}}},
        {1920,1080,2200,2008,2052,1125,1084,1089,3,{{16,76,148500},{34,74,74250},{63,78,297000}}},
        {1920,1080,2640,2448,2492,1125,1084,1089,3,{{31,75,148500},{33,73,74250},{64,77,297000}}},
        {1920,1080,2750,2558,2602,1125,1084,1089,3,{{32,72,74250}}},
        {1680, 720,3300,3040,3080, 750, 725, 730,3,{{79,0,59400}}},
        {1680, 720,3168,2908,2948, 750, 725, 730,3,{{80,0,59400}}},
        {1680, 720,2640,2380,2420, 750, 725, 730,3,{{81,0,59400}}},
        {1680, 720,2200,1940,1980, 750, 725, 730,3,{{82,0,82500},{83,0,99000}}},
        {1680, 720,2000,1740,1780, 825, 725, 730,3,{{84,0,165000},{85,0,198000}}},
        {2560,1080,3750,3558,3602,1100,1084,1089,3,{{86,0,99000}}},
        {2560,1080,3200,3008,3052,1125,1084,1089,3,{{87,0,90000}}},
        {2560,1080,3520,3328,3372,1125,1084,1089,3,{{88,0,118800}}},
        {2560,1080,3300,3108,3152,1125,1084,1089,3,{{89,0,185625}}},
        {2560,1080,3000,2808,2852,1100,1084,1089,3,{{90,0,198000}}},
        {2560,1080,2970,2778,2822,1250,1084,1089,3,{{91,0,371250}}},
        {2560,1080,3300,3108,3152,1250,1084,1089,3,{{92,0,495000}}},
        {3840,2160,5500,5116,5204,2250,2168,2178,3,{{93,103,297000}}},
        {3840,2160,5280,4896,4984,2250,2168,2178,3,{{94,104,297000},{96,106,594000}}},
        {3840,2160,4400,4016,4104,2250,2168,2178,3,{{95,105,297000},{97,107,594000}}},
        {4096,2160,5500,5116,5204,2250,2168,2178,3,{{98,0,297000}}},
        {4096,2160,5280,5064,5152,2250,2168,2178,3,{{99,0,297000},{101,0,594000}}},
        {4096,2160,4400,4184,4272,2250,2168,2178,3,{{100,0,297000},{102,0,594000}}},
    };
    // Only SVDs 129..192 have a native bit. Never reinterpret 193+ as
    // a different lower numbered VIC.
    if(vic>=129&&vic<=192)vic-=128;
    if(!vic||vic>107)return;
    for(unsigned i=0;i<sizeof formats/sizeof formats[0];i++){
        const struct Raster *f=formats+i;
        for(unsigned j=0;j<3&&f->rate[j].code;j++){
            if(f->rate[j].code!=vic&&f->rate[j].alias!=vic)continue;
            edid_add(m,(GpuTiming){f->width,f->height,f->rate[j].khz,f->htotal,f->hs,f->he,
                                   f->vtotal,f->vs,f->ve,f->flags});
            return;
        }
    }
}

static __attribute__((cold)) int edid_cta(EdidModes *m,const uint8_t *c){
    unsigned end=c[2];
    if(!end)return 1;
    if(end<4||end>127)return 0;
    if(c[1]>=3){
        for(unsigned i=4;i<end;){
            unsigned tag=c[i]>>5,size=c[i]&31;
            i++;
            if(size>end-i)return 0;
            if(tag==2)for(unsigned j=0;j<size;j++)edid_video(m,c[i+j]);
            i+=size;
        }
    }
    for(unsigned p=end;p+18<=127;p+=18)edid_detailed(m,c+p);
    return 1;
}

static __attribute__((cold)) int edid_parse(GpuTimings *list,const uint8_t *e,unsigned bytes,
                                            unsigned width,unsigned height,char name[32],unsigned *hz){
    list->count=0;name[0]=0;*hz=0;
    if(!e||bytes<128||e[0]||e[7]||e[18]!=1||e[19]>4||bytes!=128u*(e[126]+1))return 0;
    for(unsigned i=1;i<7;i++)if(e[i]!=255)return 0;
    for(unsigned i=0;i<bytes;i+=128){
        unsigned sum=0;
        for(unsigned j=0;j<128;j++)sum+=e[i+j];
        if(sum&255)return 0;
    }
    EdidModes m={list,width,height,0,0};
    const uint8_t *label=NULL;
    for(unsigned p=54;p+18<=126;p+=18){
        const uint8_t *d=e+p;
        if(!d[0]&&!d[1]&&!d[2]&&d[3]==0xfc&&!d[4])label=d+5;
        edid_detailed(&m,d);
    }
    for(unsigned i=128;i<bytes;i+=128){
        if(e[i]==2&&!edid_cta(&m,e+i)){list->count=0;return 0;}
    }
    // GOP supplies dimensions only. Report an advertised rate only if
    // all matching exact timings agree. The live display engine has priority.
    // A connector probe can request identification before scanout exists.
    if((width||height)&&!m.rate)return 1;
    if(!m.ambiguous)*hz=(m.rate+500)/1000;
    if(!label)return 1;
    unsigned n=0;
    while(n<13&&label[n]!=10){
        if(label[n]<32||label[n]>126)return 1;
        n++;
    }
    while(n&&label[n-1]==' ')n--;
    for(unsigned j=0;j<n;j++)name[j]=(char)label[j];
    name[n]=0;
    return 1;
}
#endif
