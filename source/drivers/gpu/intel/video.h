#pragma once
#include "avc.h"
#include "../../video/decoder.h"
// Intel SKL PRM volumes 2a, 2c, 5 and 6. One private VCS0 ring in
// hardware ring mode. Never switch scheduling mode on a live engine.
enum { VCS_PAGES=(MFX_END+4095)/4096, VCS_RING=4096, VCS_RING_BYTES=16384, VCS_FENCE=20480,
       VCS_IDLE=0, VCS_WAKING, VCS_READY, VCS_WAIT, VCS_FAILED };
static struct {
    EngineChannel channel;
    NativeTimer timer;
    VcsSurface surface;
    AvcScan scan;
    void (*signal)(void);
    uint64_t started,elapsed;
    unsigned error_flags,blocks,frames;
    uint8_t *mem;
    volatile uint64_t *pte;
    unsigned state,base,tail,ticket,irq,imr,stam,gt_mask,irq_count;
    unsigned gt_wake,gt_ratio,gt_saved,gt_initial;
    const char *error;
} vcs;
static uint32_t vcs_read(unsigned offset){return skl_de_read(gpu.regs,offset);}
static void vcs_write(unsigned offset,uint32_t value){
    *(volatile uint32_t *)(gpu.regs+offset)=value;
}
static void vcs_wake(int on){
    vcs_write(0xa270,0x10000|on);
    (void)vcs_read(0xd88);
}
// Skylake GT2. Acquire our own GT forcewake bit alongside the media
// request. Never wait on it or take over an existing owner's request.
enum { GT_WAKE=0xa188,GT_ACK=0x130044,GT_CAP=0x145998,GT_REQ=0xa008,GT_STAT=0xa01c };
static void vcs_gt_start(void){
    if(!vcs.gt_wake||!(vcs_read(GT_ACK)&1))return;
    unsigned cap=vcs_read(GT_CAP),max=cap&255,base=(cap>>8)&255,min=(cap>>16)&255;
    unsigned saved=vcs_read(GT_REQ);
    // RP0 is in 50 MHz units. Gen9 requests are in 50/3 MHz units.
    if(!min||min>base||base>max||max>85||saved&(1u<<31))return;
    vcs.gt_initial=vcs_read(GT_STAT)>>23;
    vcs.gt_saved=saved;
    vcs.gt_ratio=3*max;
    vcs_write(GT_REQ,vcs.gt_ratio<<23);
}
static void vcs_gt_stop(void){
    if(!vcs.gt_wake)return;
    if(vcs.gt_ratio){
        vcs_write(GT_REQ,vcs.gt_saved);
        (void)vcs_read(GT_REQ);
    }
    vcs_write(GT_WAKE,0x10000);
    (void)vcs_read(GT_ACK);
    vcs.gt_wake=vcs.gt_ratio=0;
}
static uint64_t skl_aperture(Device *d){
    unsigned units=((pci_read(d->key,0x60)>>16)&31)+1;
    uint64_t span=(uint64_t)units<<27;
    if((units&(units-1))||(gpu.capacity&&gpu.capacity!=span))return 0;
    return span;
}
static int vcs_idle(void){
    return (vcs_read(0x1209c)&0x200)&&
           (vcs_read(0x12034)&0x1ffffc)==(vcs_read(0x12030)&0x1ffff8);
}
static int vcs_present(void){
    return gpu.device&&gpu.regs&&gpu.kind==GPU_INTEL&&skylake_programmable(gpu.device->id);
}
static void vcs_restore(void){
    vcs_gt_stop();
    if(vcs.irq){
        vcs_write(SKL_MASTER,0);
        vcs_write(0x4431c,0);
        vcs_write(0x44314,vcs.gt_mask);
        vcs_write(0x120a8,vcs.imr);
        vcs_write(0x12098,vcs.stam);
        if(vcs_read(0x44318)&1)vcs_write(0x44318,1);
        (void)vcs_read(0x44318);
        irq_stop(gpu.device,&vcs.irq,NULL);
    }
    if(vcs.pte){
        for(unsigned i=0;i<VCS_PAGES;i++)vcs.pte[i]=0;
        (void)vcs.pte[VCS_PAGES-1];
        vcs.pte=NULL;
    }
    if(vcs.mem){native_release(vcs.mem);vcs.mem=NULL;}
    vcs_wake(0);
}
static int vcs_close(void){
    if(vcs.state==VCS_WAKING||vcs.state==VCS_WAIT)return 0;
    if(vcs.pte){
        if(!vcs_idle())return 0; // quarantine pages on a late DMA
        vcs_write(0x1203c,0);
        if(vcs_read(0x1203c)&1)return 0;
        vcs_write(0x12034,0);vcs_write(0x12030,0);
        vcs_write(0x12038,0);vcs_write(0x12080,0);
        (void)vcs_read(0x12080);
        vcs_restore();
    }
    if(vcs.irq)return 0;
    channel_quiesce(&vcs.channel);
    vcs.state=VCS_IDLE;vcs.error=NULL;
    return 1;
}
static void vcs_notify(void){
    void (*signal)(void)=vcs.signal;
    vcs.signal=NULL;
    if(signal)signal();
}
static void vcs_fail(const char *why){
    vcs_gt_stop();
    channel_cancel(&vcs.channel,vcs.ticket);
    vcs.state=VCS_FAILED;vcs.error=why;
    vcs_notify();
}
static volatile uint32_t *vcs_fence(void){
    return (volatile uint32_t *)(vcs.mem+VCS_FENCE);
}
static void vcs_event(void){
    if(!vcs.irq||!(vcs_read(0x44318)&1))return;
    vcs_write(0x44318,1);
    (void)vcs_read(0x44318);
    vcs.irq_count++;
    dma_acquire();
    if(vcs.state!=VCS_WAIT||*vcs_fence()!=vcs.ticket)return;
    timer_cancel(&vcs.timer);
    channel_retire(&vcs.channel,vcs.ticket);
    vcs.state=VCS_READY;
    if(vcs.surface.width){
        vcs.elapsed=ticks()-vcs.started;
        vcs.error_flags=vcs_fence()[2];
        vcs.blocks=vcs_fence()[3];
        unsigned count=(vcs.surface.width/16)*vcs.surface.mb_rows;
        if((vcs.error_flags&65535)||vcs.blocks!=(count<<16)){
            vcs_fail("AVC bitstream or incomplete picture");return;
        }
        vcs.frames++;
        vcs_notify();
    }
}
static int vcs_submit(const uint32_t *cmd,unsigned count){
    if(vcs.state!=VCS_READY||count>VCS_RING_BYTES/8||!vcs_idle())return 0;
    uint64_t due=channel_deadline(ticks(),hz/4);
    if(!timer_at_ticks(due,&vcs.timer))return 0;
    vcs.ticket=channel_begin(&vcs.channel,due);
    if(!vcs.ticket){timer_cancel(&vcs.timer);return 0;}
    unsigned tail=vcs.tail/4,limit=VCS_RING_BYTES/4;
    uint32_t *ring=(uint32_t *)(vcs.mem+VCS_RING);
    if(tail+count+20>limit){
        __builtin_memset(ring+tail,0,(limit-tail)*4);tail=0;
    }
    if(count)__builtin_memcpy(ring+tail,cmd,count*4);
    tail+=count;
    if(count){
        // Flush the picture, then snapshot status and macroblock count in
        // the same submission. The interrupt may arrive after engine idle.
        ring[tail++]=0x13000003;
        __builtin_memset(ring+tail,0,16);tail+=4;
        for(unsigned i=0;i<2;i++){
            vcs_fence()[2+i]=~0u;
            ring[tail++]=0x12400002; // MI_STORE_REGISTER_MEM, GGTT
            ring[tail++]=i?0x12868:0x12800;
            ring[tail++]=vcs.base+VCS_FENCE+8+4*i;
            ring[tail++]=0;
        }
    }
    if(tail&1)ring[tail++]=0;
    // MI_FLUSH_DW QWord to GGTT, then MI_USER_INTERRUPT. The ticket is
    // published only after all writes from this submission have drained.
    ring[tail++]=0x13004003;ring[tail++]=(vcs.base+VCS_FENCE)|4;
    ring[tail++]=0;ring[tail++]=vcs.ticket;ring[tail++]=0;
    ring[tail++]=0x01000000;
    vcs.tail=tail*4;
    vcs.state=VCS_WAIT;
    dma_release();
    vcs_write(0x12030,vcs.tail);
    return 1;
}
static uint8_t *vcs_input(void){
    return vcs.state==VCS_READY?vcs.mem+MFX_INPUT:NULL;
}
static void vcs_fragment(const uint8_t *data,unsigned start,unsigned end){
    avc_fragment(&vcs.scan,data,start,end);
}
static int vcs_decode(const uint8_t *data,unsigned n,const NativeImage *expected,void (*signal)(void)){
    AvcPicture a;
    VcsSurface surface;
    uint32_t cmd[MFX_WORDS];
    uint8_t *dst=vcs_input();
    if(!dst||n>MFX_MAX)return 0;
    if(data==dst){
        if(!avc_finish(&vcs.scan,data,n,&a))return 0;
    }else if(!avc_picture(data,n,&a))return 0;
    if(expected&&(expected->width!=a.width||expected->height!=a.height))return 0;
    unsigned words=mfx_frame(cmd,vcs.base,&a,&surface);
    if(!words)return 0;
    if(data!=dst)__builtin_memcpy(dst+a.offset,data+a.offset,a.length);
    __builtin_memset(dst+a.offset+a.length,0,64);
    vcs.started=ticks();
    if(!vcs_submit(cmd,words))return 0;
    vcs.surface=surface;vcs.signal=signal;
    return 1;
}
static int vcs_describe(NativeImage *f){
    VcsSurface s;
    if(!f||vcs.state!=VCS_READY||!mfx_surface(f->width,f->height,&s))return 0;
    f->pitch=f->uv_pitch=s.pitch;f->uv_offset=s.uv*s.pitch;f->format=INFER_NV12_Y_709;
    return 1;
}
static const uint8_t *vcs_result(void){
    return vcs.state==VCS_READY&&vcs.frames?vcs.mem+MFX_OUTPUT:NULL;
}
static const char *vcs_bind(void){
    if(vcs_read(0xd88)!=1)return "media wake unavailable";
    if(vcs_read(0x1229c)||vcs_read(0x1203c)||vcs_read(0x12038)||vcs_read(0x12080)||
       vcs_read(0x12030)||vcs_read(0x12034)||!vcs_idle()||(vcs_read(0x1209c)&256))
        return "video ring occupied";
    if(gpu.irq||vcs_read(SKL_MASTER)||vcs_read(0x4431c)||vcs_read(0x44318))
        return "IRQ occupied";
    Device *d=gpu.device;
    uint64_t base=skl_aperture(d);
    unsigned ggms=(pci_read(d->key,0x50)>>6)&3;
    if(d->length[0]!=(16u<<20)||!ggms||!base||base+(VCS_PAGES<<12)>(1ull<<(29+ggms))||
       (pci_read(d->key,4)&6)!=6)return "GGTT aperture";
    volatile uint64_t *pte=(volatile uint64_t *)(gpu.regs+(8u<<20))+(base>>12);
    if(!display_mapping((uintptr_t)pte,VCS_PAGES*8,1))return "GGTT cache type";
    for(unsigned i=0;i<VCS_PAGES;i++)if(pte[i])return "GGTT not free";
    vcs.mem=dma_pages(d->key,VCS_PAGES);
    if(!vcs.mem)return "DMA unavailable";
    vcs.imr=vcs_read(0x120a8);vcs.gt_mask=vcs_read(0x44314);vcs.stam=vcs_read(0x12098);
    if(!device_irq_start(d,VECTOR_GPU,0,&vcs.irq))return "IRQ unavailable";
    vcs.base=base;vcs.pte=pte;vcs.tail=0;
    __builtin_memset(vcs.mem,0,MFX_END);
    dma_release();
    for(unsigned i=0;i<VCS_PAGES;i++)pte[i]=((uintptr_t)vcs.mem+4096*i)|1;
    (void)pte[VCS_PAGES-1];
    for(unsigned i=0;i<VCS_PAGES;i++)
        if(pte[i]!=(((uintptr_t)vcs.mem+4096*i)|1))return "GGTT mapping";
    vcs_write(0x12098,~0u);
    vcs_write(0x120a8,vcs.imr&~1u);
    vcs_write(0x44314,vcs.gt_mask&~1u);
    vcs_write(0x4431c,1);
    vcs_write(SKL_MASTER,1u<<31);
    vcs_write(0x12080,base);
    vcs_write(0x12038,base+VCS_RING);
    vcs_write(0x12034,0);vcs_write(0x12030,0);
    (void)vcs_read(0x12030);
    vcs_write(0x1203c,(VCS_RING_BYTES-4096)|1);
    if(!(vcs_read(0x1203c)&1))return "ring disabled";
    vcs_gt_start();
    return NULL;
}
static void vcs_timer(NativeTimer *t,uint64_t late){
    (void)t;(void)late;
    if(vcs.state==VCS_WAIT){vcs_fail("completion timeout");return;}
    if(vcs.state!=VCS_WAKING)return;
    const char *error=vcs_bind();
    if(error){
        if(!vcs.pte)vcs_restore();
        vcs_fail(error);return;
    }
    vcs.state=VCS_READY;
    vcs.surface=(VcsSurface){0};vcs.error_flags=vcs.blocks=vcs.frames=0;
    if(!vcs_submit(NULL,0))vcs_fail("ring self-test rejected");
}
static int vcs_open(void){
    if(!vcs_present()||vcs.state!=VCS_IDLE||vcs.irq||(vcs_read(0xd88)&1))return 0;
    vcs.timer.fire=vcs_timer;
    if(!timer_after_ms(1,&vcs.timer))return 0;
    vcs.state=VCS_WAKING;
    if(gpu.device->length[0]==(16u<<20)&&
       display_mapping((uintptr_t)gpu.regs+GT_ACK,GT_CAP+4-GT_ACK,1)&&
       !(vcs_read(GT_ACK)&1)){
        vcs.gt_wake=1;
        vcs_write(GT_WAKE,0x10001);
    }
    vcs_wake(1);
    return 1;
}
// Only explicit diagnostic export untiles the entire frame.
static unsigned vcs_readback(uint8_t *dst){
    const uint8_t *src=vcs_result();
    if(!src)return 0;
    VcsSurface s=vcs.surface;
    unsigned bytes=s.width*s.height*3/2;
    if(!dst)return bytes;
    for(unsigned j=0;j<s.height*3/2;j++){
        unsigned y=j<s.height?j:j-s.height+s.uv;
        for(unsigned i=0;i<s.width;i+=16)
            __builtin_memcpy(dst+j*s.width+i,src+video_y_offset(s.pitch,i,y),16);
    }
    return bytes;
}
#include "../../../services/reports/format.h"
static void skl_media_info(Report *r){
    SAY("VCS ");DEC(vcs.state);SAY(" | interrupts ");DEC(vcs.irq_count);
    if(vcs.error){SAY(" | ");SAY(vcs.error);}
    if(!vcs.pte)return;
    SAY(" | fence ");DEC(*vcs_fence());SAY(" / ");DEC(vcs.ticket);ENDL();
    SAY("Head ");HEX(vcs_read(0x12034),8);SAY(" tail ");HEX(vcs_read(0x12030),8);
    SAY(" mode ");HEX(vcs_read(0x1209c),8);SAY(" IIR ");HEX(vcs_read(0x44318),8);
    SAY(" errors ");HEX(vcs_read(0x120b0),8);
    if(vcs.gt_ratio){
        ENDL();SAY("GT MHz | initial ");DEC((vcs.gt_initial*50+1)/3);
        SAY(" | requested ");DEC(vcs.gt_ratio*50/3);
        SAY(" | current ");DEC(((vcs_read(GT_STAT)>>23)*50+1)/3);
    }
    if(vcs.surface.width){
        ENDL();SAY("AVC ");DEC(vcs.frames);SAY(" | MFD ");HEX(vcs.error_flags,8);
        SAY(" | MB ");HEX(vcs.blocks,8);SAY(" | ticks ");DEC(vcs.elapsed);
    }
}
#undef DEC
#undef HEX
#undef SAY
#undef ENDL
static const FrameDecoder skl_decoder={
    .name="Intel Skylake VCS0",.present=vcs_present,.open=vcs_open,.close=vcs_close,
    .event=vcs_event,.report=skl_media_info,.readback=vcs_readback,
    .max_bytes=MFX_MAX,.input=vcs_input,.fragment=vcs_fragment,
    .describe=vcs_describe,.submit=vcs_decode,.result=vcs_result
};
