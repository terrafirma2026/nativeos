// RK3588 non-secure TRNGv1. Accept an already seeded, idle handoff only.
// No clock, reset or secure-world configuration changes.
#include "core/dma.h"
#include "scmi_clock.h"
enum { TRNG_IRQ=432, TRNG_SEEDED=1u<<9, TRNG_READY=1 };
static struct {
    uintptr_t base;
    EngineChannel channel;
} trng;
static int rk_rng_idle(uintptr_t base){
    return (read32(base+4)&(0xc0000000u|TRNG_SEEDED))==TRNG_SEEDED;
}
static int rk_rng_irq(unsigned id){
    if(id!=TRNG_IRQ||!trng.base)return 0;
    if(channel_live(&trng.channel)&&!entropy_batch.event&&(read32(trng.base+0x14)&TRNG_READY)){
        // Leave the ready latch set until the foreground has read the data.
        write32(trng.base+0x10,0);
        entropy_batch.event=channel_expired(&trng.channel,arm_ticks())?2:1;
    }
    return 1;
}
static void rk_rng_cancel(void){
    if(!channel_live(&trng.channel))return;
    uintptr_t base=trng.base;
    write32(base+0x10,0);
    write32(base,0);
    write32(base+0x14,TRNG_READY);
    read32(base+0x14);
    channel_retire(&trng.channel,channel_ticket(&trng.channel));
    entropy_batch.event=0;
}
static uint64_t rk_rng_request(uint32_t *out,uint64_t now){
    EngineChannel *ch=&trng.channel;
    uintptr_t base=trng.base;
    if(!channel_live(ch)){
        if(read32(base+0x10)||!rk_rng_idle(base))return UINT64_MAX;
        unsigned stale=read32(base+0x14);
        if(stale&~3u)return UINT64_MAX;
        write32(base+0x14,stale);
        if(read32(base+0x14))return UINT64_MAX;
        write32(base+0x60,1000); // automatic reseed after 16000 bytes
        write32(base+8,8); // 256 bits
        channel_begin(ch,channel_deadline(now,(hz+99)/100));
        dma_release();
        write32(base+0x10,0x80000001);
        write32(base,1);
        return ch->end;
    }
    if(!entropy_batch.event&&!channel_expired(ch,now))return ch->end;
    unsigned changed=0;
    if(entropy_batch.event==1&&rk_rng_idle(base)&&read32(base+0x14)==TRNG_READY){
        for(unsigned i=0;i<8;i++){
            out[i]=read32(base+0x20+4*i);
            changed|=out[i]^out[0];
        }
    }
    rk_rng_cancel();
    if(changed)return 0;
    for(unsigned i=0;i<8;i++)((volatile uint32_t *)out)[i]=0;
    return UINT64_MAX;
}
static void rk_rng_attach(const void *dt){
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-rng");
    uintptr_t base=rk_window(dt,n,0,0xfe378000,0x200);
    if(!base||trng.base)return;
    unsigned irq=spi(dt,n);
    if(irq==TRNG_IRQ&&rk_scmi_clocks(dt,n,12,0)&&read32(base+0xf0)==0x46bc&&
       !read32(base+0x10)&&rk_rng_idle(base)&&gic_route(irq,1)){
        trng.base=base;
        entropy_batch.request=rk_rng_request;
        entropy_batch.cancel=rk_rng_cancel;
    }
    device("Hardware random generator",base,0x088000,irq,trng.base?"TRNGv1":NULL);
}
