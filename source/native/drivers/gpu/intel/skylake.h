#include "../../../core/dma.h"
// Intel Skylake display engine. PRM Vol 2c part 2, PLANE_* pp.559–607,
// PIPE_FRMCNT / PIPE_SCANLINE, TRANS_CONF and TRANS_* timing registers.
// https://cdrdv2-public.intel.com/685882/intel-gfx-prm-osrc-skl-vol02c-commandreference-registers-part2.pdf#page=627
// Caller owns the validated uncached BAR0 mapping and both GOP surfaces.
// All surface addresses below are GGTT byte offsets, never CPU addresses.
#ifndef NATIVE_SKYLAKE_H
#define NATIVE_SKYLAKE_H
#include "../../../../display/frame.h"

static inline uint32_t skl_de_read(volatile uint8_t *regs,unsigned offset){
    return *(volatile const uint32_t *)(regs+offset);
}
static inline int skl_running(volatile uint8_t *regs,unsigned pipe){
    if(!regs||((uintptr_t)regs&3)||pipe>2)return 0;
    // Both wells must be on for the ordinary A/B/C transcoders. A
    // disabled well reads back as zero, which is also a valid GGTT base.
    uint32_t power=skl_de_read(regs,0x45404);
    if(power==UINT32_MAX||(power&0x50000000)!=0x50000000)return 0;
    uint32_t conf=skl_de_read(regs,0x70008+pipe*0x1000);
    return (conf&0xc0600000)==0xc0000000; // enabled, active, progressive
}
static inline int skl_linear_rgb(uint32_t ctl){
    // No keying, render compression, disabled trickle feed, tiling,
    // async addressing, stereo mask, alpha, rotation or must-be-zero bits.
    const uint32_t disallow=(3u<<21)|(3u<<14)|(7u<<10)|(3u<<8)|(15u<<4)|7u;
    return (ctl&(0x8f000000u|disallow))==0x84000000u;
}
static inline uint32_t skl_live(volatile uint8_t *regs,unsigned pipe){
    if(!skl_running(regs,pipe)||!skl_linear_rgb(skl_de_read(regs,0x70180+pipe*0x1000)))
        return UINT32_MAX;
    uint32_t address=skl_de_read(regs,0x701ac+pipe*0x1000);
    return (address&0x3ffff)?UINT32_MAX:address;
}
// Only after validating the live pipe. A changed programmed address
// means there is a second latch pending even if SURFLIVE matches.
static inline int skl_posted(volatile uint8_t *regs,unsigned pipe,uint32_t offset){
    return skl_de_read(regs,0x7019c+pipe*0x1000)==offset;
}
static inline uint32_t skl_scanline(volatile uint8_t *regs,unsigned pipe){
    if(!skl_running(regs,pipe))return UINT32_MAX;
    // Output timing only. Display fetch may run hundreds of lines ahead.
    uint32_t line=skl_de_read(regs,0x70000+pipe*0x1000);
    return (line&0x7fffe000)?UINT32_MAX:line&0x1fff;
}
static inline uint32_t skl_frame(volatile uint8_t *regs,unsigned pipe){
    // The complete 32-bit count advances at vblank, including wrap to 0.
    if(!skl_running(regs,pipe))return UINT32_MAX;
    return skl_de_read(regs,0x70040+pipe*0x1000);
}

static inline int skl_surface_range(const Display *m,uint32_t offset){
    // Linear scanout requires 256 KiB alignment despite the 4 KiB field.
    // Allow 136 additional PTEs for hardware prefetch. The caller must
    // also check the actual aperture, mapped space and GOP buffer length.
    uint64_t bytes=(uint64_t)m->pitch*m->height*4;
    return !(offset&0x3ffff)&&offset+bytes+136*4096<=(1ull<<32);
}
static int skl_plane(volatile uint8_t *regs,unsigned pipe,const Display *m,uint32_t offset){
    if(!m||m->width<64||!m->height||m->height>4096||m->pitch<m->width||
       m->pitch>8192||(m->pitch&15)||(unsigned)m->red_first>1||
       !skl_surface_range(m,offset)||!skl_running(regs,pipe))return 0;
    unsigned d=pipe*0x1000;
    uint32_t ctl=skl_de_read(regs,0x70180+d);
    if(!skl_linear_rgb(ctl)||((ctl>>20)&1)!=(unsigned)m->red_first)return 0;
    unsigned w=m->width-1,h=m->height-1;
    if(skl_de_read(regs,0x70188+d)!=m->pitch/16|| // linear stride in 64-byte units
       skl_de_read(regs,0x7018c+d)||skl_de_read(regs,0x701a4+d)||
       skl_de_read(regs,0x70190+d)!=((h<<16)|w)||
       skl_de_read(regs,0x6001c+d)!=((w<<16)|h))return 0;
    // Never claim a pending or partially applied flip.
    return skl_posted(regs,pipe,offset)&&skl_de_read(regs,0x701ac+d)==offset;
}

static int skl_flip_capable(volatile uint8_t *regs,unsigned pipe,const Display *m,uint32_t offset){
    uint32_t current=skl_live(regs,pipe);
    if(current==UINT32_MAX||!skl_plane(regs,pipe,m,current)||!skl_surface_range(m,offset))return 0;
    uint32_t gap=current<offset?offset-current:current-offset;
    if(gap&&gap<m->pitch*m->height*4)return 0;
    // No second transcoder (including WD or eDP) or overlay may be
    // consuming the old front buffer when Native starts reusing it.
    unsigned d=pipe*0x1000;
    if((pipe!=0&&(skl_de_read(regs,0x70008)>>30))||
       (pipe!=1&&(skl_de_read(regs,0x71008)>>30))||
       (pipe!=2&&(skl_de_read(regs,0x72008)>>30))||
       (skl_de_read(regs,0x7e008)>>30)||(skl_de_read(regs,0x7f008)>>30)||
       (skl_de_read(regs,0x70280+d)>>31)||(skl_de_read(regs,0x70380+d)>>31)||
       (skl_de_read(regs,0x70080+d)&0x27))return 0;
    // Leave global buffering, FBC, stereo, panel self refresh and scaling
    // entirely under firmware control. Pipe C has only one scaler.
    unsigned scaler=0x68180+pipe*0x800;
    if((skl_de_read(regs,0x44500)&1)||(skl_de_read(regs,0x43208)>>31)||
       (skl_de_read(regs,0x70020+d)>>31)||(skl_de_read(regs,0x60800+d)>>31)||
       (skl_de_read(regs,scaler)>>31)||(pipe<2&&(skl_de_read(regs,scaler+0x100)>>31)))return 0;
    uint32_t h=skl_de_read(regs,0x60000+d),v=skl_de_read(regs,0x6000c+d);
    if((h&0xe000e000)||(v&0xe000f000)||(h&0x1fff)!=m->width-1||
       (v&0xfff)!=m->height-1||(h>>16)<m->width||(v>>16)<m->height+4||
       skl_de_read(regs,0x60010+d)!=v)return 0;
    // Require an ordinary enabled HDMI/DVI/DP SST route to ports B–E.
    uint32_t ddi=skl_de_read(regs,0x60400+d);
    unsigned port=(ddi>>28)&7;
    if(!(ddi>>31)||!port||port>4||((ddi>>24)&7)>2||(ddi&(1u<<15)))return 0;
    return (skl_de_read(regs,0x64000+port*0x100)&0x80000080)==0x80000000;
}

// Arm a previously validated address for the next vblank. The posting
// read only drains the MMIO write. Reuse waits for PLANE_SURFLIVE.
static int skl_flip(volatile uint8_t *regs,unsigned pipe,uint32_t offset){
    if((offset&0x3ffff)||!skl_running(regs,pipe)||
       !skl_linear_rgb(skl_de_read(regs,0x70180+pipe*0x1000)))return 0;
    volatile uint32_t *surf=(volatile uint32_t *)(regs+0x7019c+pipe*0x1000);
    dma_publish32(surf,offset);
    (void)*surf;
    return 1;
}
#endif
