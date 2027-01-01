// Synthetic monitor data exercises exact timing extraction independently
// of UEFI, PCI and the host computer's display.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/gpu/edid.h"

static uint8_t e[384];
static char name[32];
static unsigned hz;
static GpuTimings modes;
static const uint8_t hd[18]={
    0x02,0x3a,0x80,0x18,0x71,0x38,0x2d,0x40,0x58,0x2c,0x45,0,0,0,0,0,0,0x1e
};
static void init(unsigned extensions){
    memset(e,0,sizeof e);
    memset(e+1,255,6);e[18]=1;e[19]=4;e[20]=0x80;e[126]=extensions;
    e[75]=0xfc;memcpy(e+77,"Test 1080p\n  ",13);
    for(unsigned i=1;i<=extensions;i++){e[i*128]=2;e[i*128+1]=3;}
}
static void checksum(uint8_t *p){
    unsigned sum=0;
    for(unsigned i=0;i<127;i++)sum+=p[i];
    p[127]=(uint8_t)-sum;
}
static int parse(void){
    for(unsigned i=0;i<=e[126];i++)checksum(e+i*128);
    return edid_parse(&modes,e,128*(e[126]+1),1920,1080,name,&hz);
}
static void detailed(void){
    init(0);
    uint8_t *d=e+54;
    memcpy(d,hd,18);
    for(unsigned flags=0;flags<4;flags++){
        d[17]=0x18|(flags<<1);
        assert(parse()&&modes.count==1&&hz==60&&!strcmp(name,"Test 1080p"));
        GpuTiming *t=modes.mode;
        assert(t->flags==flags&&t->clock_khz==148500&&timing_millihz(t)==60000);
        assert(t->width==1920&&t->htotal==2200&&t->hsync_start==2008&&t->hsync_end==2052);
        assert(t->height==1080&&t->vtotal==1125&&t->vsync_start==1084&&t->vsync_end==1089);
    }
    // All packed high bits contribute to the real porches and widths.
    d[3]=0x80;d[4]=0x73;d[6]=80;
    d[8]=16;d[9]=5;d[10]=0x45;d[11]=0x95;
    assert(parse()&&modes.count==1);
    assert(modes.mode->htotal==2816&&modes.mode->hsync_start==2448&&modes.mode->hsync_end==2709);
    assert(modes.mode->vtotal==1160&&modes.mode->vsync_start==1100&&modes.mode->vsync_end==1121);
    // Reject interlace, stereo, composite sync, borders, empty pulses
    // and blanking intervals which cannot contain the two sync edges.
    const unsigned bad[][2]={{17,0x9e},{17,0x3e},{17,0x10},{17,8},{15,1},{16,1},
                             {9,0},{8,0},{10,0x40},{10,5},{4,0x70},{6,9}};
    for(unsigned i=0;i<sizeof bad/sizeof bad[0];i++){
        memcpy(d,hd,18);d[bad[i][0]]=bad[i][1];
        assert(parse()&&!modes.count&&!hz&&!name[0]);
    }
    puts("PASS EDID exact DTD geometry, high bits, sync polarity and malformed timings");
}
static void video(void){
    init(2);
    memcpy(e+54,hd,18);
    uint8_t *c=e+128;
    // Native 16 matches the base DTD. Aliases 76, 69 and 68 repeat
    // existing timings. VIC 5 is interlaced, 193 must never become 65.
    uint8_t svd[]={0x90,76,4,69,19,68,5,193,0,128,1,107};
    c[4]=0x40|sizeof svd;memcpy(c+5,svd,sizeof svd);
    c[2]=5+sizeof svd;
    uint8_t *next=e+256;
    next[2]=7;next[4]=0xe2;next[5]=0x0e;next[6]=31; // 4:2:0-only ignored
    memcpy(next+7,hd,18);
    assert(parse()&&modes.count==5&&hz==60);
    const GpuTiming *t=modes.mode;
    assert(t[1].width==1280&&t[1].height==720&&t[1].htotal==1650&&t[1].clock_khz==74250);
    assert(t[1].hsync_start==1390&&t[1].hsync_end==1430&&timing_millihz(t+1)==60000);
    assert(t[2].htotal==1980&&t[2].hsync_start==1720&&timing_millihz(t+2)==50000);
    assert(t[3].width==640&&t[3].flags==0&&timing_millihz(t+3)==59940);
    assert(t[4].width==3840&&t[4].height==2160&&timing_millihz(t+4)==60000);
    next[4]=0x42;next[5]=75;next[6]=31;
    assert(parse()&&modes.count==6&&!hz&&name[0]=='T');
    assert(t[5].width==1920&&t[5].htotal==2640&&t[5].hsync_start==2448&&
           t[5].hsync_end==2492&&timing_millihz(t+5)==50000);
    // An explicit conflicting polarity is a distinct timing.
    next[7+17]=0x18;
    assert(parse()&&modes.count==7&&!t[6].flags);
    puts("PASS CTA VDB, native flag, aliases, 720p/1080p/2160p, conflicting rates and CTA DTD");
}
static void bounds(void){
    init(1);
    memcpy(e+54,hd,18);
    uint8_t *c=e+128;
    c[2]=6;c[4]=0x42;c[5]=16;
    assert(!parse()&&!modes.count&&!hz&&!name[0]); // block overruns DTD offset
    c[4]=0x41;c[2]=128;
    assert(!parse()&&!modes.count);
    c[2]=6;assert(parse()&&modes.count==1);
    e[255]^=1;
    assert(!edid_parse(&modes,e,256,1920,1080,name,&hz)&&!modes.count);
    for(unsigned n=0;n<256;n++)assert(!edid_parse(&modes,e,n,1920,1080,name,&hz));
    // A dense inventory saturates the mode array without a stale rate.
    init(2);
    e[130]=4;
    for(unsigned i=0;i<6;i++){
        memcpy(e+132+18*i,hd,18);e[132+18*i]+=i+1;
    }
    c=e+256;
    unsigned pos=4;
    for(unsigned first=1;first<=107;first+=31){
        unsigned size=first+30>107?108-first:31;
        c[pos++]=0x40|size;
        for(unsigned j=0;j<size;j++)c[pos++]=first+j;
    }
    c[2]=pos;
    assert(parse()&&modes.count==48&&!hz);
    init(0);
    assert(parse()&&!modes.count&&!hz&&!name[0]);
    puts("PASS EDID truncation, extension checksum, malformed CTA bounds and 48-mode cap");
}
int main(void){detailed();video();bounds();}
