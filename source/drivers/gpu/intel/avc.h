#pragma once
#include "../../video/avc.h"
// Skylake PRM vol 8 (AVC decoder) and vol 2a (MFX/MFD commands).
// All frame addresses are offsets in the private GGTT span.
// Reserve the first 32 KiB for ring, status and completion storage.
enum {
    MFX_INTRA=32*1024,MFX_DEBLOCK=64*1024,MFX_BSD=128*1024,MFX_MPR=160*1024,
    MFX_MV=192*1024,MFX_INPUT=MFX_MV+1024*1024,MFX_OUTPUT=MFX_INPUT+1024*1024,
    MFX_END=MFX_OUTPUT+1920*1088*3/2,
    MFX_MAX=MFX_OUTPUT-MFX_INPUT-4096,MFX_WORDS=5+6+61+10+36+10+17+26+71+11+6
};
typedef struct {
    unsigned width,height,pitch,uv,mb_rows;
} VcsSurface;
static uint32_t *mfx_cmd(uint32_t *p,uint32_t id,unsigned words){
    p[0]=(id<<16)|(words-2);
    __builtin_memset(p+1,0,(words-1)*4);
    return p+words;
}
static int mfx_surface(unsigned width,unsigned height,VcsSurface *out){
    if(!width||!height||(width&15)||(height&1)||width>1920||height>1088)return 0;
    unsigned mb_rows=(height+15)/16;
    unsigned pitch=(width+127)&~127u,uv=(height+31)&~31u;
    unsigned rows=uv+((height/2+31)&~31u);
    if(pitch*rows>MFX_END-MFX_OUTPUT||width*mb_rows*8>MFX_INPUT-MFX_MV)return 0;
    *out=(VcsSurface){width,height,pitch,uv,mb_rows};
    return 1;
}
static unsigned mfx_frame(uint32_t *cmd,unsigned base,const AvcPicture *a,VcsSurface *out){
    if(!a->length||a->length>MFX_MAX||a->header_bits>=8*a->length||base>UINT32_MAX-MFX_END||
       !mfx_surface(a->width,a->height,out))return 0;
    unsigned w=a->width/16,h=out->mb_rows;
    int filtered=a->deblock!=1;
    // One unreferenced, progressive 4:2:0 I picture, long slice format.
    uint32_t *p=cmd,*next=mfx_cmd(p,0x7000,5);
    p[1]=(1u<<17)|(filtered?512:256)|2;
    p=next;next=mfx_cmd(p,0x7001,6);
    p[2]=((h*16-1)<<18)|((a->width-1)<<4);
    p[3]=0x48000003|((out->pitch-1)<<3);
    p[4]=out->uv;
    p=next;next=mfx_cmd(p,0x7002,61);
    p[filtered?4:1]=base+MFX_OUTPUT;
    p[13]=base+MFX_INTRA;p[16]=base+MFX_DEBLOCK;
    p=next;next=mfx_cmd(p,0x7004,10);
    p[1]=base+MFX_BSD;p[4]=base+MFX_MPR;
    for(unsigned i=0;i<2;i++){
        p=next;next=mfx_cmd(p,0x7007,18);
        p[1]=i;
        __builtin_memset(p+2,16,48); // flat intra/inter 4x4 matrices
    }
    p=next;next=mfx_cmd(p,0x7125,10);
    p[1]=1; // frame store IDs, no remapping
    p=next;next=mfx_cmd(p,0x7100,17);
    p[1]=w*h-1;p[2]=((h-1)<<16)|(w-1);
    p[3]=(a->chroma&31u)*0x01010000;
    p[4]=(1<<10)|(a->intra<<5)|(1<<4)|(1<<2);
    p=next;next=mfx_cmd(p,0x7003,26);
    p[1]=base+MFX_INPUT;
    p=next;next=mfx_cmd(p,0x7102,71);
    p[34]=base+MFX_MV;
    p=next;next=mfx_cmd(p,0x7103,11);
    p[1]=2;
    p[3]=(a->deblock<<27)|(a->qp<<16)|((a->beta&15)<<8)|(a->alpha&15);
    p[5]=h<<16;p[6]=1<<19;
    p=next;next=mfx_cmd(p,0x7128,6);
    p[1]=a->length;
    p[4]=((a->header_bits>>3)<<16)|0x88|(a->header_bits&7);
    return next-cmd;
}
// Legacy Y tile: eight 16-byte columns, each 32 scanlines high.
static unsigned mfx_offset(const VcsSurface *s,unsigned x,unsigned y){
    return (y&~31u)*s->pitch+(x>>4)*512+(y&31)*16+(x&15);
}
