// Linear 32-bit scanout. One bounded command list, one DMA ticket and
// one end-of-list interrupt. Unsupported tiles stay with the compositor.
#include "tiles.h"
#include "core/dma.h"
typedef struct {uint32_t word[32];} RgaCommand;
enum { RGA_PAGES=(TILE_LIMIT*sizeof(RgaCommand)+4095)/4096 };
static struct {
    EngineChannel channel;
    RgaCommand *list;
    unsigned key,targets,failed;
} raster2d;

static int rga_copyable(const uint32_t *src,unsigned pitch,Damage r){
    uintptr_t p=(uintptr_t)src;
    if((p&3)||pitch<(unsigned)r.w||pitch>8192)return 0;
    uint64_t bytes=((uint64_t)(r.h-1)*pitch+r.w)*4;
    uintptr_t list=(uintptr_t)raster2d.list;
    if(!dma_buffer32(raster2d.key,src,bytes)||(p<list+RGA_PAGES*4096&&p+bytes>list))return 0;
    // Also exclude inactive planes. They can rejoin the desktop after hotplug.
    for(unsigned i=0;i<gpu_count;i++){
        const Display *fb=&gpu_fb[i].mode;
        uintptr_t pixels=(uintptr_t)fb->pixels;
        if(p<pixels+4ULL*fb->pitch*fb->height&&p+bytes>pixels)return 0;
    }
    return 1;
}
static int rga_encode(RgaCommand *cmd,const GpuHead *head,const GpuTile *tile,
                      const SceneList *scene,const uint32_t *base){
    const Display *out=&head->fb;
    Damage r=tile->rect;
    if(r.w<2||r.h<2||r.w>4096||r.h>4096)return 0;
    unsigned pitch=0;
    if(!tile->op&&base&&outputs.wall_w&&outputs.wall_h&&
       (outputs.count>1||screen.width!=outputs.wall_w||screen.height!=outputs.wall_h))return 0;
    // Source coordinates stay desktop-relative across a display seam.
    const uint32_t *src=tile_pixels(tile,scene,base,screen.width,&pitch);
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
    cmd->word[15]=(uintptr_t)(out->pixels+(r.y-head->y)*out->pitch+(r.x-head->x));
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
// Output order and origins can change. Only the originally admitted
// address, pitch and dimensions may be submitted to this DMA engine.
static int rga_slot(const Display *fb){
    for(unsigned i=0;i<gpu_count;i++)if(display_same(fb,&gpu_fb[i].mode))return (int)i;
    return -1;
}
static int rga_render(const Display *out,const SceneList *scene,const uint32_t *base,
                      Damage *damage,unsigned n){
    if(raster2d.failed)return GPU_FAULT;
    EngineChannel *ch=&raster2d.channel;
    TilePlan plan;
    if(executing!=&desktop_job||!outputs.count||outputs.count>BOARD_OUTPUTS||
       channel_busy(ch)||io_busy(ch)||!tile_plan(&plan,scene,out,damage,n))return GPU_DECLINED;
    unsigned used=0;
    for(unsigned i=0;i<outputs.count;i++){
        const GpuHead *head=outputs.heads+i;
        int slot=rga_slot(&head->fb);
        if(slot<0)return GPU_DECLINED;
        for(unsigned j=0;j<plan.count;j++){
            GpuTile t=plan.tiles[j];
            t.rect=tile_intersect(t.rect,head->x,head->y,&head->fb);
            if(!t.rect.w)continue;
            if((raster2d.targets&(1u<<slot))&&used<TILE_LIMIT&&
               rga_encode(raster2d.list+used,head,&t,scene,base))used++;
            else if(!tile_cpu(&plan,t.rect))return GPU_DECLINED;
        }
    }
    if(!used||DISPLAY_DUE()||!rga_idle())return GPU_DECLINED;
    rga_reset();
    if(!rga_idle())io_delay(ticks_us(10));
    unsigned ticket=channel_begin(ch,channel_deadline(ticks(),ticks_ms(100)));
    if(rga_submit((uintptr_t)raster2d.list,used)&&io_await(rga_done,ch,ch)==IO_DONE){
        dma_acquire();
        channel_retire(ch,ticket);
        return tile_commit(&plan,damage);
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
    return GPU_DECLINED;
}
static void rga_start(void){
    unsigned targets=0;
    for(unsigned i=0;i<gpu_count;i++)if(rga_target(&gpu_fb[i].mode))targets|=1u<<i;
    if(raster2d.list){
        if(graphics.render==rga_render)raster2d.targets=targets;
        return;
    }
    if(!targets||!rga_open(&raster2d.key))return;
    raster2d.list=dma_pages(raster2d.key,RGA_PAGES);
    if(!raster2d.list){rga_close();return;}
    raster2d.targets=targets;
    gpu_bind((GpuBackend){.name="Rockchip RGA2E",.features=GPU_DMA|GPU_FILL,
                          .render=rga_render,.shutdown=rga_close});
}
