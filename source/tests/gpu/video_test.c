#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "core/dma.h"
#include "core/timers/queue.h"
enum {SKL_MASTER=0x44200,VECTOR_GPU=234,GPU_INTEL=1};
typedef struct {unsigned id,key,length[3];} Device;
static uint8_t bar[16<<20] __attribute__((aligned(4096)));
static Device d={0x19128086,1,{sizeof bar}};
static struct {unsigned kind,irq,capacity;Device *device;volatile uint8_t *regs;} gpu={1,0,0,&d,bar};
static uint64_t hz=1000000000,gpu_irqs;
static unsigned live;
static uint64_t ticks(void){return 100;}
static int timer_at_ticks(uint64_t due,NativeTimer *t){t->due=due;return 1;}
static int timer_after_ms(unsigned ms,NativeTimer *t){return timer_at_ticks(ticks()+ms*1000000,t);}
static void timer_cancel(NativeTimer *t){t->due=0;}
static unsigned pci_read(unsigned key,unsigned reg){
    assert(key==1);
    return reg==4?7:reg==0x50?0x1c1:1<<16;
}
static int display_mapping(uintptr_t base,uint64_t n,int regs){
    if(regs&&base==(uintptr_t)bar+0x130044&&n==0x14599c-0x130044)return 1;
    return regs&&base==(uintptr_t)bar+(8<<20)+524288&&n==1325*8;
}
static int skylake_programmable(unsigned id){return id==d.id;}
static unsigned skl_de_read(volatile uint8_t *p,unsigned offset){return *(volatile uint32_t *)(p+offset);}
static void *dma_pages(unsigned key,unsigned n){
    assert(key==d.key&&!live);live=1;return aligned_alloc(4096,4096*n);
}
static void native_release(void *p){assert(live);live=0;free(p);}
static int device_irq_start(Device *dev,unsigned v,unsigned n,unsigned *irq){
    assert(dev==&d&&v==VECTOR_GPU&&!n&&!*irq);*irq=1;return 1;
}
static void irq_stop(Device *dev,unsigned *irq,void *pin){
    assert(dev==&d&&*irq&&!pin);*irq=0;
}
#include "drivers/gpu/intel/video.h"
static void wake(void){
    vcs_write(0xd88,0);
    assert(decoder_open()&&!decoder_open()&&!decoder_close());
    assert(decoder_owner==&skl_decoder&&!decoder_owner->input());
    if(vcs.gt_wake)vcs_write(GT_ACK,1);
    vcs_write(0xd88,1);vcs_write(0x1209c,512);
    vcs_timer(&vcs.timer,0);
}
int main(void){
    assert(!decoder_open()&&decoder_close()&&!decoder_owner);
    gpu.device=NULL;
    assert(!decoder_register(&skl_decoder)&&!decoder_open());
    gpu.device=&d;
    assert(decoder_register(&skl_decoder)&&!decoder_register(&skl_decoder));
    assert(!decoder_owner&&!live&&!vcs.irq&&!vcs_read(0xd88));
    vcs_write(0xd88,1);
    assert(!decoder_open()&&!decoder_owner);
    vcs_write(0x1203c,1);
    wake();
    assert(!live&&vcs.state==VCS_FAILED&&decoder_close());
    vcs_write(0x1203c,0);
    vcs_write(0x880000,3);
    wake();
    assert(!live&&vcs_read(0x880000)==3&&decoder_close());
    vcs_write(0x880000,0);
    vcs_write(GT_ACK,0);
    vcs_write(GT_CAP,0x060e16);
    vcs_write(GT_REQ,18u<<23);
    wake();
    assert(vcs_read(GT_REQ)==(66u<<23));
    assert(live&&vcs.state==VCS_WAIT&&vcs.ticket==1&&vcs.tail==24);
    assert(vcs_read(0x12038)==0x10001000&&vcs_read(0x12080)==0x10000000);
    vcs_write(0x44318,1);decoder_irq(++gpu_irqs);
    assert(vcs.state==VCS_WAIT);
    *vcs_fence()=1;decoder_irq(gpu_irqs);
    assert(vcs.state==VCS_WAIT);
    decoder_irq(++gpu_irqs);
    assert(vcs.state==VCS_READY);
    NativeImage too_big={.width=3840,.height=2160};
    assert(!decoder_owner->describe(&too_big));
    NativeImage hd={.width=1920,.height=1080};
    assert(decoder_owner->describe(&hd)&&hd.uv_offset==1920*1088&&hd.pitch==1920);
    VcsSurface layout;
    assert(mfx_surface(1920,1080,&layout)&&layout.mb_rows==68);
    assert(video_y_offset(layout.pitch,1919,1088+544-1)==MFX_END-MFX_OUTPUT-1);
    vcs_write(0x12034,24);
    uint8_t stream[]={0,0,1,0x67,0x42,0xc0,0x1f,0x95,0x90,0x0a,0x01,0x46,0xc0,
        0,0,1,0x68,0xcb,0x8f,0x20,0,0,1,0x65,0xb8,4,0x0c,0xf1,0x18,0xa0};
    assert(!decoder_owner->submit(stream,18,NULL,NULL)&&decoder_owner->submit(stream,sizeof stream,NULL,NULL));
    NativeImage f={.width=640,.height=640};
    assert(decoder_owner&&!decoder_owner->describe(&f));
    assert(vcs.surface.width==640&&vcs.surface.pitch==640&&vcs.surface.uv==640);
    assert(video_y_offset(vcs.surface.pitch,639,959)==614399);
    uint32_t *cmds=(uint32_t *)(vcs.mem+VCS_RING+24);
    assert(cmds[0]==0x70000003&&cmds[MFX_WORDS-6]==0x71280004);
    assert(cmds[MFX_WORDS-2]==0x4008c&&cmds[MFX_WORDS-4]==23);
    assert(vcs.mem[MFX_INPUT+23]==0x65&&!decoder_owner->input());
    assert(cmds[MFX_WORDS+6]==0x12800&&cmds[MFX_WORDS+10]==0x12868);
    assert(vcs_fence()[2]==~0u&&vcs_fence()[3]==~0u);
    vcs_write(0x12034,vcs.tail);
    vcs_fence()[2]=0;vcs_fence()[3]=1600u<<16;
    *vcs_fence()=vcs.ticket;decoder_irq(++gpu_irqs);
    assert(vcs.state==VCS_READY&&vcs.frames==1&&decoder_owner->describe(&f)&&f.uv_offset==409600);
    unsigned n=decoder_owner->readback(NULL);
    assert(n==640*640*3/2);
    uint8_t *pixels=malloc(n);
    vcs.mem[MFX_OUTPUT+video_y_offset(640,639,639)]=23;
    vcs.mem[MFX_OUTPUT+video_y_offset(640,639,959)]=17;
    assert(decoder_owner->readback(pixels)==n&&pixels[640*640-1]==23&&pixels[n-1]==17);
    free(pixels);
    uint8_t *input=decoder_owner->input();
    assert(input==vcs.mem+MFX_INPUT);
    memcpy(input,stream,sizeof stream);
    memset(input+sizeof stream,0x55,256-sizeof stream);
    decoder_owner->fragment(input,0,128);
    decoder_owner->fragment(input,128,256);
    assert(vcs.scan.checked==256);
    assert(decoder_owner->submit(input,256,&f,NULL)&&!decoder_owner->input());
    assert(!memcmp(input,stream,sizeof stream)&&input[255]==0x55&&!input[256]);
    vcs_timer(&vcs.timer,0);
    assert(vcs_read(GT_REQ)==(18u<<23)&&vcs_read(GT_WAKE)==0x10000);
    assert(vcs.state==VCS_FAILED&&!decoder_close()&&live);
    assert(decoder_owner&&!decoder_owner->input()&&!decoder_open());
    vcs_write(0x12034,vcs.tail);
    assert(decoder_close()&&!live&&!vcs_read(0x880000)&&!vcs.irq);
    assert(!decoder_owner&&decoder_driver==&skl_decoder);
    // Unavailable wake, invalid clock limits or disabled
    // turbo must all leave the platform request unchanged.
    unsigned prior=18u<<23;
    vcs.gt_wake=1;
    vcs_write(GT_ACK,0);
    vcs_gt_start();
    assert(!vcs.gt_ratio&&vcs_read(GT_REQ)==prior);
    vcs_write(GT_ACK,1);
    vcs_write(GT_CAP,0x160e06);
    vcs_gt_start();
    assert(!vcs.gt_ratio&&vcs_read(GT_REQ)==prior);
    vcs_write(GT_CAP,0x060e16);
    vcs_write(GT_REQ,prior|(1u<<31));
    vcs_gt_start();
    assert(!vcs.gt_ratio&&vcs_read(GT_REQ)==(prior|(1u<<31)));
    vcs_write(GT_REQ,prior);
    vcs_gt_start();
    assert(vcs.gt_ratio==66&&vcs_read(GT_REQ)==(66u<<23));
    vcs_gt_stop();
    assert(vcs_read(GT_REQ)==prior&&!vcs.gt_wake);
    puts("PASS Gen9 exclusion, ring ownership, completion fence and timeout quarantine");
}
