// BCM2711 full DMA channels, legacy 32-bit bus addresses. A page of
// uncached control blocks and constant source words stays with the channel.
#include "tiles.h"
#include "../../core/dma.h"
typedef struct {
    uint32_t info,source,destination,length,stride,next,reserved[2];
} BcmBlock;
typedef struct {BcmBlock cb[FILL_LIMIT];uint32_t ink[FILL_LIMIT];} BcmList;
_Static_assert(sizeof(BcmBlock)==32&&sizeof(BcmList)<=4096,"BCM DMA page");
enum { BCM_ACTIVE=1,BCM_END=2,BCM_IRQ=4,BCM_ERROR=256,BCM_WAIT=1u<<28,
       BCM_2D=2,BCM_RESPONSE=8,BCM_INC_DEST=16,BCM_INTERRUPT=1 };
static struct {
    volatile uint32_t *reg;
    BcmList *list;
    EngineChannel channel;
    volatile unsigned event;
    unsigned batches,fault;
} blitter;
static inline uint32_t bcm_bus(const void *p){return 0xc0000000u|(uint32_t)(uintptr_t)p;}
static void bcm_encode(BcmList *list,const Display *out,const GpuFill *fills,unsigned n){
    for(unsigned i=0;i<n;i++){
        Damage r=fills[i].rect;
        list->ink[i]=fills[i].ink;
        unsigned last=i+1==n;
        list->cb[i]=(BcmBlock){
            .info=BCM_2D|BCM_INC_DEST|BCM_RESPONSE|(last?BCM_INTERRUPT:0),
            .source=bcm_bus(list->ink+i),
            .destination=bcm_bus(out->pixels+r.y*out->pitch+r.x),
            .length=((unsigned)(r.h-1)<<16)|(r.w*4),
            .stride=(out->pitch-r.w)<<18,
            .next=last?0:bcm_bus(list->cb+i+1)
        };
    }
}
unsigned pi_display_batches(void){return blitter.batches;}
void pi_display_irq(void){
    volatile uint32_t *r=blitter.reg;
    if(!r)return;
    unsigned cs=r[0];
    if(cs&BCM_IRQ){
        r[0]=BCM_IRQ|(cs&(BCM_ACTIVE|BCM_WAIT));
        blitter.event=cs;
    }
}
static int bcm_done(void *ctx,Engine *e){
    EngineChannel *ch=ctx;
    if(!blitter.event&&!channel_expired(ch,e->now)){
        channel_due(ch,e);
        return IO_PENDING;
    }
    unsigned cs=blitter.reg[0];
    if((cs&(BCM_ACTIVE|BCM_END|BCM_ERROR))==BCM_END)return IO_DONE;
    return IO_FAILED;
}
static int bcm_render(const Display *out,const SceneList *scene,const uint32_t *base,
                      Damage *damage,unsigned n){
    if(blitter.fault)return GPU_FAULT;
    if(n!=1||executing!=&desktop_job)return GPU_DECLINED;
    Damage original=*damage,r=original;
    if(r.x<0){r.w+=r.x;r.x=0;}
    if(r.y<0){r.h+=r.y;r.y=0;}
    if(r.x+r.w>(int)out->width)r.w=(int)out->width-r.x;
    if(r.y+r.h>(int)out->height)r.h=(int)out->height-r.y;
    GpuFill fills[FILL_LIMIT];
    unsigned count;
    int left=tile_plan(scene,r,base!=NULL,damage,fills,&count);
    if(left<0){*damage=original;return -1;}
    EngineChannel *ch=&blitter.channel;
    volatile uint32_t *regs=blitter.reg;
    if(io_busy(ch)||channel_busy(ch)||(regs[0]&(BCM_ACTIVE|BCM_ERROR))){
        *damage=original;return -1;
    }
    bcm_encode(blitter.list,out,fills,count);
    unsigned ticket=channel_begin(ch,channel_deadline(ticks(),ticks_ms(100)));
    blitter.event=0;
    regs[0]=BCM_END|BCM_IRQ;
    regs[1]=bcm_bus(blitter.list);
    dma_publish32(regs,BCM_WAIT|BCM_ACTIVE);
    if(io_await(bcm_done,ch,ch,INT64_MAX)==IO_DONE){
        dma_acquire();
        channel_retire(ch,ticket);
        regs[0]=BCM_END|BCM_IRQ;
        if(!blitter.batches++)pi_log("Framebuffer DMA complete\n");
        return left;
    }
    channel_cancel(ch,ticket);
    regs[0]=1u<<31;
    io_delay(ticks_ms(1));
    if(regs[0]&((1u<<31)|0x40|BCM_ACTIVE)){
        pi_log("Framebuffer DMA reset failed\n");
        blitter.fault=1;
        return GPU_FAULT;
    }
    gpu_bind((GpuBackend){.name="Linear framebuffer"});
    // Retain the descriptor page on failure. A later interrupt cannot
    // retire a new operation on this channel.
    pi_log("Framebuffer DMA stopped\n");
    *damage=original;
    return -1;
}
static void bcm_start(void){
    uintptr_t fb=(uintptr_t)screen.pixels;
    uint64_t bytes=(uint64_t)screen.pitch*screen.height*4;
    if(fb<0x4000000||fb>=0x40000000||bytes>0x40000000-fb||screen.pitch>8191)return;
    BcmList *list=(void *)pages_get(1,1);
    if(!list)return;
    blitter.reg=pi_display_channel();
    if(!blitter.reg){pages_put((uintptr_t)list);return;}
    blitter.list=list;
    gpu_bind((GpuBackend){.name="BCM2711 framebuffer DMA",.features=GPU_DMA|GPU_FILL,
                          .render=bcm_render});
}
