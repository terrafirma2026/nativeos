// Share one tile plan across Mali draws and RGA2E copies. Submit only
// disjoint rectangles. Unhandled tiles stay with the CPU compositor.
#include "tiles.h"
#include "core/dma.h"
#include "mali_display.h"
typedef struct {uint32_t word[32];} RgaCommand;
enum { RGA_PAGES=(TILE_LIMIT*sizeof(RgaCommand)+4095)/4096 };
static struct {
    EngineChannel channel;
    RgaCommand *list;
    unsigned key,targets,failed,closed;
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
    io_listen(&io_slots[WAKE_GPU]);
    return IO_PENDING;
}
// Output order and origins can change. Only the originally admitted
// address, pitch and dimensions may be submitted to this DMA engine.
static int rk_slot(const Display *fb){
    for(unsigned i=0;i<gpu_count;i++)if(display_same(fb,&gpu_fb[i].mode))return (int)i;
    return -1;
}
static int rk_render(const Display *out,const SceneList *scene,const uint32_t *base,
                      Damage *damage,unsigned n){
    if(raster2d.failed||mali_frames<0||mali_frames==2)return GPU_FAULT;
    if(!mali_frames&&!raster2d.targets)return GPU_DECLINED;
    EngineChannel *ch=&raster2d.channel;
    TilePlan plan;
    if(executing!=&desktop_job||!outputs.count||outputs.count>BOARD_OUTPUTS||
       channel_busy(ch)||io_busy(ch)||!tile_classify(&plan,scene,out,damage,n))return GPU_DECLINED;
    MaliDraw draws[MALI_DRAWS];
    unsigned slots[BOARD_OUTPUTS],used=0,ndraw=0;
    for(unsigned i=0;i<outputs.count;i++){
        int slot=rk_slot(&outputs.heads[i].fb);
        if(slot<0)return GPU_DECLINED;
        slots[i]=slot;
    }
    if(mali_frames==1&&plan.left){
        unsigned left=0;
        for(unsigned j=0;j<plan.left;j++){
            Damage r=plan.cpu[j];
            unsigned start=ndraw;
            // Commit the whole rectangle or leave it intact for the CPU.
            // The two clips of a glyph use the same desktop-relative origin.
            for(unsigned i=0;i<outputs.count;i++){
                const GpuHead *head=outputs.heads+i;
                Damage clip=tile_intersect(r,head->x,head->y,&head->fb);
                if(!clip.w)continue;
                if(DISPLAY_DUE())return GPU_DECLINED;
                unsigned added=(mali_targets&(1u<<slots[i]))?
                    mali_layers(scene,clip,head,slots[i],draws+ndraw,MALI_DRAWS-ndraw,&plan.budget):0;
                if(!added){ndraw=start;break;}
                ndraw+=added;
            }
            if(ndraw==start)plan.cpu[left++]=r;
        }
        plan.left=left;
    }
    for(unsigned i=0;i<outputs.count;i++){
        const GpuHead *head=outputs.heads+i;
        unsigned slot=slots[i];
        for(unsigned j=0;j<plan.count;j++){
            GpuTile t=plan.tiles[j];
            t.rect=tile_intersect(t.rect,head->x,head->y,&head->fb);
            if(!t.rect.w)continue;
            if(mali_frames==1&&(mali_targets&(1u<<slot))&&ndraw<MALI_DRAWS&&
               (t.op?t.op->kind==FILL:!base)){
                draws[ndraw++]=(MaliDraw){slot,t.rect.x-head->x,t.rect.y-head->y,
                                         t.rect.w,t.rect.h,t.op?t.op->ink:0,0,0,0};
            }else if((raster2d.targets&(1u<<slot))&&used<TILE_LIMIT&&
               rga_encode(raster2d.list+used,head,&t,scene,base))used++;
            else if(!tile_cpu(&plan,t.rect))return GPU_DECLINED;
        }
    }
    if((!used&&!ndraw)||DISPLAY_DUE()||(used&&!rga_idle()))return GPU_DECLINED;
    if(ndraw){
        if(io_busy(&mali_frames)||!board_mali_submit(draws,ndraw))return GPU_DECLINED;
        if(io_await(mali_frame_done,NULL,&mali_frames)!=IO_DONE)return GPU_FAULT;
        if(!used)return tile_commit(&plan,damage);
    }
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
    raster2d.closed=1;
    raster2d.targets=0;
    if(!board_mali_active())gpu_bind((GpuBackend){.name="Linear framebuffer"});
    arm_log("RGA stopped\n");
    return GPU_DECLINED;
}
static void rk_bind(void){
    gpu_bind((GpuBackend){.name="Rockchip graphics",.features=GPU_DMA|GPU_FILL,
                          .render=rk_render,.shutdown=rk_graphics_close});
}
static void rga_start(void){
    unsigned targets=0;
    for(unsigned i=0;i<gpu_count;i++)if(rga_target(&gpu_fb[i].mode))targets|=1u<<i;
    if(raster2d.list){
        if(graphics.render==rk_render&&!raster2d.closed)raster2d.targets=targets;
        return;
    }
    if(!targets||!rga_open(&raster2d.key))return;
    raster2d.list=dma_pages(raster2d.key,RGA_PAGES);
    if(!raster2d.list){rga_close();return;}
    raster2d.targets=targets;
    rk_bind();
}
