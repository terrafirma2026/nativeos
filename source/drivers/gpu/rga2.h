// Linear 32-bit scanout. One bounded command list, one DMA ticket and
// one end-of-list interrupt. Unsupported tiles stay with the compositor.
#include "tiles.h"
#include "core/dma.h"
typedef struct {uint32_t word[32];} RgaCommand;
enum { RGA_PAGES=(TILE_LIMIT*sizeof(RgaCommand)+4095)/4096 };
static struct {
    EngineChannel channel;
    RgaCommand *list;
    Display target;
    unsigned key,failed;
} raster2d;

static int rga_copyable(const uint32_t *src,unsigned pitch,Damage r){
    uintptr_t p=(uintptr_t)src;
    if((p&3)||pitch<(unsigned)r.w||pitch>8192)return 0;
    uint64_t bytes=((uint64_t)(r.h-1)*pitch+r.w)*4;
    const Display *out=&raster2d.target;
    uintptr_t pixels=(uintptr_t)out->pixels,list=(uintptr_t)raster2d.list;
    return dma_buffer32(raster2d.key,src,bytes)&&
           (p+bytes<=pixels||p>=pixels+4ULL*out->pitch*out->height)&&
           (p+bytes<=list||p>=list+RGA_PAGES*4096);
}
static int rga_encode(RgaCommand *cmd,const GpuTile *tile,const SceneList *scene,const uint32_t *base){
    const Display *out=&raster2d.target;
    Damage r=tile->rect;
    if(r.w<2||r.h<2||r.w>4096||r.h>4096)return 0;
    unsigned pitch=0;
    const uint32_t *src=tile_pixels(tile,scene,base,out->width,&pitch);
    if(src&&!rga_copyable(src,pitch,r))return 0;
    // The compositor already emitted display-order words. Identical
    // source and destination channel order preserves all four bytes.
    uint32_t extent=((unsigned)(r.h-1)<<16)|(r.w-1);
    memset(cmd,0,sizeof *cmd);
    if(src){
        cmd->word[2]=(uintptr_t)src;
        cmd->word[6]=pitch;
        cmd->word[7]=extent;
    }else{
        cmd->word[0]=2; // constant foreground colour
        cmd->word[11]=tile->op?tile->op->ink:0;
    }
    cmd->word[15]=(uintptr_t)(out->pixels+r.y*out->pitch+r.x);
    cmd->word[18]=out->pitch;
    cmd->word[19]=extent;
    return 1;
}
static int rga_done(void *ctx,Engine *turn){
    EngineChannel *ch=ctx;
    int rc=rga_result();
    if(rc)return rc;
    if(channel_expired(ch,turn->now))return IO_TIMEOUT;
    channel_due(ch,turn);
    return IO_PENDING;
}
static int rga_render(const Display *out,const SceneList *scene,const uint32_t *base,
                      Damage *damage,unsigned n){
    if(raster2d.failed)return GPU_FAULT;
    const Display *target=&raster2d.target;
    EngineChannel *ch=&raster2d.channel;
    if(n!=1||executing!=&desktop_job||out->pixels!=target->pixels||out->pitch!=target->pitch||
       out->width!=target->width||out->height!=target->height||channel_busy(ch)||io_busy(ch))
        return GPU_DECLINED;
    Damage original=*damage;
    GpuTile tiles[TILE_LIMIT];
    unsigned count,used=0;
    int left=tile_plan(scene,tile_clip(out,original),damage,tiles,&count);
    if(left<0)goto decline;
    for(unsigned i=0;i<count;i++){
        // Join vertically adjacent runs only when the same operation
        // supplies the pixels. A full desktop fill becomes one command.
        GpuTile *t=tiles+i;
        while(i+1<count){
            GpuTile *next=tiles+i+1;
            if(t->op!=next->op||t->rect.x!=next->rect.x||t->rect.w!=next->rect.w||
               t->rect.y+t->rect.h!=next->rect.y||t->rect.h+next->rect.h>4096)break;
            t->rect.h+=next->rect.h;
            i++;
        }
        if(rga_encode(raster2d.list+used,t,scene,base))used++;
        else if(left<MAX_LAYERS*2)damage[left++]=t->rect;
        else goto decline;
    }
    if(!used||DISPLAY_DUE()||!rga_idle())goto decline;
    rga_reset();
    if(!rga_idle())io_delay(ticks_us(10));
    unsigned ticket=channel_begin(ch,channel_deadline(ticks(),ticks_ms(100)));
    if(rga_submit((uintptr_t)raster2d.list,used)&&io_await(rga_done,ch,ch)==IO_DONE){
        dma_acquire();
        channel_retire(ch,ticket);
        return left;
    }
    channel_cancel(ch,ticket);
    rga_reset();
    io_delay(ticks_ms(1));
    if(!rga_idle()){
        raster2d.failed=1;
        arm_log("RGA reset failed, scanout fenced\n");
        return GPU_FAULT;
    }
    // Keep failed commands reserved. Only a confirmed stop allows the
    // software compositor to repaint possibly incomplete regions.
    dma_acquire();
    rga_close();
    gpu_bind((GpuBackend){.name="Linear framebuffer"});
    arm_log("RGA stopped, CPU rendering\n");
decline:
    *damage=original;
    return GPU_DECLINED;
}
static void rga_start(void){
    if(!rga_open(&screen,&raster2d.key))return;
    raster2d.list=dma_pages(raster2d.key,RGA_PAGES);
    if(!raster2d.list){rga_close();return;}
    raster2d.target=screen;
    gpu_bind((GpuBackend){.name="Rockchip RGA2E",.features=GPU_DMA|GPU_FILL,
                          .render=rga_render,.shutdown=rga_close});
}
