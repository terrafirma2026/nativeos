// Fake Skylake display engine. A SURF write arms a flip. Only the fake
// vblank below commits it to SURFLIVE and increments the frame count.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/gpu/intel/skylake.h"

static uint32_t image[0x80000/4],snapshot[0x80000/4];
static volatile uint8_t *regs=(volatile uint8_t *)image;
#define REG(at) image[(at)/4]
enum { FRONT=0x40000,BACK=0x840000 };

static void setup(unsigned pipe){
    memset(image,0,sizeof image);
    unsigned d=pipe*0x1000;
    screen=(Display){NULL,1920,1080,1936,pipe==1};
    REG(0x45404)=0x50000000;
    REG(0x70008+d)=0xc0000000;
    REG(0x70180+d)=0x84000000u|(screen.red_first<<20);
    REG(0x70188+d)=121;
    REG(0x70190+d)=(1079u<<16)|1919;
    REG(0x6001c+d)=(1919u<<16)|1079;
    REG(0x7019c+d)=REG(0x701ac+d)=FRONT;
    REG(0x60000+d)=(2199u<<16)|1919;
    REG(0x6000c+d)=REG(0x60010+d)=(1124u<<16)|1079;
    REG(0x60400+d)=0x80000000u|((pipe+1)<<28)|(pipe<<24);
    REG(0x64100+pipe*0x100)=0x80000000;
}
static void rejected(unsigned addr,uint32_t change){
    REG(addr)^=change;
    assert(!skl_flip_capable(regs,0,&screen,BACK));
    REG(addr)^=change;
}
int main(void){
    for(unsigned pipe=0;pipe<3;pipe++){
        unsigned d=pipe*0x1000;
        setup(pipe);
        assert(skl_plane(regs,pipe,&screen,FRONT));
        assert(!skl_plane(regs,pipe,&screen,BACK));
        assert(skl_flip_capable(regs,pipe,&screen,FRONT));
        assert(skl_flip_capable(regs,pipe,&screen,BACK));
        REG(0x70040+d)=UINT32_MAX;
        REG(0x70000+d)=1079;
        assert(skl_frame(regs,pipe)==UINT32_MAX&&skl_scanline(regs,pipe)==1079);
        memcpy(snapshot,image,sizeof image);
        assert(skl_flip(regs,pipe,BACK));
        snapshot[(0x7019c+d)/4]=BACK;
        assert(!memcmp(image,snapshot,sizeof image));
        assert(skl_live(regs,pipe)==FRONT&&!skl_flip_capable(regs,pipe,&screen,FRONT));
        REG(0x701ac+d)=BACK;REG(0x70040+d)++;
        assert(!skl_frame(regs,pipe)&&skl_live(regs,pipe)==BACK);
        assert(skl_flip_capable(regs,pipe,&screen,FRONT));
        skl_flip(regs,pipe,FRONT);
        assert(REG(0x7019c+d)==FRONT&&skl_live(regs,pipe)==BACK);
    }
    setup(0);
    // 4 KiB alignment alone does not satisfy Skylake linear scanout.
    assert(!skl_flip_capable(regs,0,&screen,BACK+4096));
    assert(!skl_flip_capable(regs,0,&screen,FRONT+0x40000));
    assert(!skl_flip_capable(regs,0,&screen,0xff800000));
    assert(!skl_flip_capable(regs,0,NULL,FRONT));
    assert(!skl_plane(regs,3,&screen,FRONT));
    assert(!skl_plane(NULL,0,&screen,FRONT));
    assert(!skl_plane(regs+1,0,&screen,FRONT));
    assert(skl_live(regs,3)==UINT32_MAX&&skl_scanline(regs,3)==UINT32_MAX);
    memcpy(snapshot,image,sizeof image);
    assert(!skl_flip(regs,0,BACK+4096)&&!skl_flip(regs,3,BACK));
    assert(!memcmp(image,snapshot,sizeof image));
    // Bit changes in programmed format, order, tiling, alpha, panning,
    // interlace or the current live surface must disqualify the path.
    unsigned bits[]={31,26,22,21,20,15,14,12,11,10,9,8,7,6,5,4,2,1,0};
    for(unsigned i=0;i<sizeof bits/sizeof bits[0];i++)rejected(0x70180,1u<<bits[i]);
    rejected(0x45404,1u<<30);rejected(0x45404,1u<<28);
    rejected(0x70008,1u<<30);rejected(0x70008,1u<<21);
    rejected(0x7019c,0x40000);rejected(0x701ac,0x40000);
    rejected(0x70190,1);rejected(0x6001c,1);
    rejected(0x70188,1);rejected(0x7018c,1);rejected(0x701a4,1);
    rejected(0x60000,1);rejected(0x6000c,1);rejected(0x60010,1);
    // Keep the current image intact when another engine owns scanout.
    unsigned other[]={0x71008,0x72008,0x7e008,0x7f008,0x70280,0x70380,
                      0x43208,0x70020,0x60800,0x68180,0x68280,0x60400,0x64100};
    for(unsigned i=0;i<sizeof other/sizeof other[0];i++)rejected(other[i],1u<<31);
    rejected(0x44500,1);rejected(0x70080,0x27);
    rejected(0x60400,3u<<24);rejected(0x64100,1u<<7);
    assert(!memcmp(image,snapshot,sizeof image));
    REG(0x70000)=REG(0x701ac)=UINT32_MAX;
    assert(skl_live(regs,0)==UINT32_MAX&&skl_scanline(regs,0)==UINT32_MAX);
    REG(0x7019c)=REG(0x701ac)=0;
    assert(skl_plane(regs,0,&screen,0)&&skl_live(regs,0)==0);
    REG(0x70180)=0;
    skl_flip(regs,0,BACK);
    assert(!REG(0x7019c)&&skl_live(regs,0)==UINT32_MAX);
    REG(0x70180)=0x84000000;
    REG(0x45404)=0;
    skl_flip(regs,0,BACK);
    assert(!REG(0x7019c)&&skl_live(regs,0)==UINT32_MAX);
    puts("Skylake: 3 pipes, RGB/BGR, padded stride, vblank flips, disabled and unsafe modes passed");
}
