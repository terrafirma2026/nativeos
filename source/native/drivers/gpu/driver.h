// Native display controller. The firmware owns link training at boot.
// Only touch complete, validated scanouts after ExitBootServices.
#include "../../core/dma.h"
#include "intel/family.h"
#include "intel/ports.h"
#include "intel/skylake.h"
#include "bochs.h"
enum { GPU_LINEAR,GPU_INTEL,GPU_BOCHS,GPU_VIRTIO };
static struct {
    unsigned kind,rescan,generation,mask,observed,debouncing,restore;
    int route[5],pipe;
    Device *device;
    volatile uint8_t *regs;
    uint64_t aperture,capacity,distance;
    uint64_t seen;
    unsigned irq,irq_pipe,saved_mask;
    EngineChannel flip;
    uint32_t pending; // Submission ticket for the single latch timer.
    unsigned front,retired,failures,relist,boot_height;
    NativeTimer confirm,latch;
} gpu;
static const char *gpu_name(const Device *d){
    if(!gpu.device||gpu.device!=d)return NULL;
    if(gpu.kind==GPU_VIRTIO)return "VirtIO GPU";
    return gpu.kind==GPU_INTEL?"Native Skylake":"Native DISPI";
}

static void gpu_detect_later(void){if(gpu.regs)gpu.rescan=1;}
static void gpu_recheck(NativeTimer *t,uint64_t late){
    (void)t;(void)late;
    gpu.rescan=1;desk.dirty=1;
}
static void output_changed(void){
    if(!desk.showing)return;
    display_reflow();
    Damage p=desktop_primary();
    panel.mx=p.x+p.w/2;panel.my=p.y+p.h/2;
    surface->valid=0;
    if(shown(APP_SETTINGS))device_sync();
}
static void gpu_scan(int immediate);
#include "modes.h"
static int ui_arrange(const UiMonitor *out,unsigned n){
    if(!out||desk.frame||gpu.pending||gpu.debouncing||trial.phase||n<2||!mode_routes_live())return 0;
    // When a tile is dropped, keep the pointer on the same physical
    // pixel of the monitor that was under it, even if the origin moved.
    const GpuHead *at=panel.pointer?output_at(panel.mx,panel.my):NULL;
    GpuHead saved=at?*at:(GpuHead){0};
    int x=panel.mx-(int)saved.x,y=panel.my-(int)saved.y;
    if(!apply_layout(&connected,out,n))return 0;
    output_changed();
    for(unsigned i=0;at&&i<outputs.count;i++){
        const GpuHead *o=outputs.heads+i;
        if(o->fb.pixels==saved.fb.pixels){
            panel.mx=o->x+x;panel.my=o->y+y;
            break;
        }
    }
    return 1;
}
static void add_output(MonitorList *list,unsigned id,unsigned idx,const char *name){
    if(list->count>=DISPLAY_MAX)return;
    unsigned n=list->count++;
    UiMonitor *m=list->monitors+n;
    m->id=id;list->index[n]=idx;
    copy_text(m->name,sizeof m->name,name);
    if(idx>=gpu_count)return;
    const GpuSurface *s=gpu_fb+idx;
    m->width=s->mode.width;m->height=s->mode.height;
    if(!gpu.generation){
        m->hz=s->hz;
        if(*s->name)copy_text(m->name,sizeof m->name,s->name);
    }
    m->active=1;
    for(unsigned j=0;j<n;j++)if(list->index[j]==idx)m->mirrored=1;
    m->selectable=!m->mirrored;
}
static int extra_output(unsigned i){
    const Display *d=&gpu_fb[i].mode;
    return d->red_first==gpu_fb[0].mode.red_first&&
           display_mapping((uintptr_t)d->pixels,(uint64_t)d->height*d->pitch*4,0);
}
static unsigned surface_for(int pipe){
    if(pipe<0)return DISPLAY_MAX;
    for(unsigned i=0;i<gpu_count;i++){
        Display *m=&gpu_fb[i].mode;
        uint64_t offset=(uintptr_t)m->pixels-gpu.aperture;
        if(offset>UINT32_MAX||(i&&(!extra_output(i)||
           (gpu.capacity&&(offset>=gpu.capacity||gpu_fb[i].bytes>gpu.capacity-offset)))))continue;
        if(!i&&gpu.front)offset+=gpu.distance;
        if(skl_plane(gpu.regs,pipe,m,(uint32_t)offset))return i;
    }
    return DISPLAY_MAX;
}
static void gpu_inventory(void){
    MonitorList list={0};
    gpu.pipe=-1;
    if(gpu.regs){
        for(unsigned i=0;i<5;i++)if(gpu.mask!=UINT32_MAX&&(gpu.mask&(1u<<i))){
            char label[]="Intel DDI A";
            label[10]+=(char)i;
            unsigned idx=surface_for(gpu.route[i]);
            if(idx==0&&gpu.pipe<0)gpu.pipe=gpu.route[i];
            add_output(&list,16+i,idx,label);
        }
    }else{
        for(unsigned i=0;i<gpu_count;i++){
            if(i&&!extra_output(i))continue;
            char name[]="Display 1";name[8]+=(char)i;
            add_output(&list,1+i,i,name);
        }
    }
    if(!recall_display(&list)&&!default_layout(&list)){
        // No verified independent destination. Keep the boot framebuffer
        // writable for recovery without inventing a connected monitor.
        for(unsigned i=0;i<list.count;i++){
            UiMonitor *m=list.monitors+i;
            m->active=m->primary=m->mirrored=m->selectable=0;
        }
        connected=list;outputs.count=0;screen=gpu_fb[0].mode;monitor_revision++;
    }
    if(gpu.front&&outputs.count<=1)screen.pixels=gpu_fb[0].mode.pixels+gpu.distance/4;
    output_changed();
}
static void gpu_scan(int immediate){
    gpu.rescan=0;
    if(!gpu.regs)return;
    int routes[5];
    unsigned mask=skl_ports(gpu.regs,routes);
    if(mask==UINT32_MAX)return;
    int changed=!same_routes(mask,routes);
    if(!changed&&!immediate){gpu.debouncing=0;return;}
    if(!immediate&&(!gpu.debouncing||mask!=gpu.observed)){
        gpu.observed=mask;gpu.debouncing=1;
        timer_after_ms(100,&gpu.confirm);
        return;
    }
    gpu.debouncing=0;
    if(!changed&&monitor_revision)return;
    if(trial.phase)mode_end();
    gpu.mask=mask;
    for(unsigned i=0;i<5;i++)gpu.route[i]=routes[i];
    if(monitor_revision)gpu.generation++;
    gpu_inventory();
}
static void ui_detect(void){
    if(gpu.pending||desk.frame||gpu_switching())gpu_detect_later();
    else gpu_scan(1);
}
static int intel_start(Device *d){
    if(!d->assigned||!skylake_graphics(d->id)||d->class_rev>>8!=0x030000||
       d->length[0]<0xc4004||!(pci_read(d->key,4)&2)||
       (d->bar[2]&9)!=8)return 0;
    uint64_t base=pci_base(d,0),fb=pci_base(d,2);
    if(base<0x100000||fb!=(uintptr_t)screen.pixels||base==fb||
       (base&4095)||!display_mapping(base,0xc4004,1)||
       !display_mapping(fb,frame_bytes(),0))return 0;
    gpu.regs=(volatile uint8_t *)(uintptr_t)base;
    gpu.aperture=fb;gpu.capacity=d->length[2];
    gpu.kind=GPU_INTEL;
    gpu.mask=UINT32_MAX;
    gpu_scan(1);
    return 1;
}
static int intel_back(uint64_t *distance){
    if(!skylake_programmable(gpu.device->id)||gpu.pipe<0||!gpu.capacity||
       connected.count!=1||gpu_count!=1)return 0;
    uint64_t bytes=frame_bytes(),step=(bytes+0x3ffff)&~0x3ffffULL;
    uint64_t extent=step+bytes+136*4096;
    // BAR capacity alone does not convey ownership of a single GGTT page.
    if(extent>gpu.capacity||extent>gpu_fb[0].bytes||extent>UINT32_MAX||
       !skl_flip_capable(gpu.regs,gpu.pipe,&screen,(uint32_t)step))return 0;
    *distance=step;
    return 1;
}
// A timeout disables page reuse. Only a verified change of the live
// surface can retire a late latch. Never count it as an on-time frame.
static void follow_scanout(uint32_t live){
    if((live&&live!=gpu.distance)||gpu.front==(live!=0)||!skl_posted(gpu.regs,gpu.pipe,live))return;
    if(channel_draining(&gpu.flip))channel_quiesce(&gpu.flip);
    gpu.front=live!=0;
    screen.pixels=gpu_fb[0].mode.pixels+live/4;
    surface->valid=0;panel_valid=0;
}
#include "intel/flip_irq.h"
static void flip_failed(void){
    flip_irq_stop();
    channel_cancel(&gpu.flip,gpu.pending);
    gpu.failures++;gpu.pending=0;
    if(gpu.kind==GPU_INTEL&&gpu.pipe>=0)
        follow_scanout(skl_live(gpu.regs,gpu.pipe));
    else if(gpu.kind==GPU_BOCHS){
        gpu.front=bochs_y&&*bochs_y==bochs_rows;
        channel_quiesce(&gpu.flip); // DISPI has synchronous register readback.
    }
    screen.pixels=gpu_fb[0].mode.pixels+gpu.front*(gpu.distance/4);
    graphics.features&=~GPU_FLIP;
    surface->scratch=NULL;surface->valid=0;panel_valid=0;desk.dirty=1;
}
static void flip_retire(void){
    if(!channel_retire(&gpu.flip,gpu.pending))return;
    gpu.front^=1;gpu.pending=0;gpu.retired++;
}
static void flip_complete(int expired){
    if(!channel_active(&gpu.flip,gpu.pending))return;
    uint32_t live=skl_live(gpu.regs,gpu.pipe);
    uint32_t target=(uint32_t)(gpu.distance*(gpu.front^1));
    if(!expired&&live!=UINT32_MAX&&live!=target)return; // stale edge
    timer_cancel(&gpu.latch);
    if(live==target&&skl_posted(gpu.regs,gpu.pipe,target))flip_retire();
    else flip_failed();
}
static void gpu_flip_irq(void){
    uint64_t seq=gpu_irqs;
    if(seq==gpu.seen)return;
    gpu.seen=seq;
    if(flip_ack(flip_mask()))flip_complete(0);
}
static void gpu_latched(NativeTimer *t,uint64_t late){
    (void)late;
    if(t==&gpu.latch)flip_complete(1);
}
static int gpu_begin(void){
    if(gpu.pending||gpu_switching()||trial.due)return 0;
    if(gpu.relist&&!desk.borrowed){
        gpu.relist=0;monitor_revision++;
        if(shown(APP_SETTINGS))device_sync();
    }
    if(gpu.rescan&&!desk.borrowed)gpu_scan(0);
    if(gpu.restore&&!desk.borrowed&&!gpu.debouncing){
        gpu.restore=0;
        restore_display();
        if(gpu_switching())return 0;
    }
    raster_origin=0;
    if(surface->scratch){
        if(gpu.kind==GPU_INTEL){
            if(!clock_ready)return 1;
            if(gpu.pipe<0||connected.count!=1||!flip_irq_start()){
                flip_failed();return 1;
            }
        }
        screen.pixels=gpu_fb[0].mode.pixels+(gpu.front^1)*(gpu.distance/4);
    }else if(gpu.pipe>=0&&outputs.count==1){
        // A previously timed-out flip may latch late. Follow only the
        // two verified surface addresses and fully repaint the new one.
        if(gpu.failures&&gpu.distance)follow_scanout(skl_live(gpu.regs,gpu.pipe));
        uint32_t y=skl_scanline(gpu.regs,gpu.pipe);
        if(y>32&&y<screen.height)raster_origin=y-32;
    }
    return 1;
}
static void gpu_present(void){
    if(!surface->scratch||channel_busy(&gpu.flip))return;
    display_finish();
    if(gpu.kind==GPU_BOCHS){
        gpu.pending=channel_begin(&gpu.flip,0);
        if(!bochs_present(gpu.front^1)){flip_failed();return;}
        flip_retire();
    }else if(!clock_ready){
        // Firmware's first frame was drawn in place. Both pages must
        // receive a full paint before any incremental update can reuse one.
        surface->initialized=0;
    }else{
        uint32_t next=(uint32_t)(gpu.distance*(gpu.front^1));
        if(!skl_flip_capable(gpu.regs,gpu.pipe,&gpu_fb[0].mode,next)){
            flip_failed();return;
        }
        uint64_t now=ticks();
        gpu.pending=channel_begin(&gpu.flip,channel_deadline(now,ticks_ms(100)));
        if(skl_flip(gpu.regs,gpu.pipe,next)){
            if(!timer_at_ticks(gpu.flip.end,&gpu.latch))flip_failed();
        }else{
            channel_quiesce(&gpu.flip); // Pipe went away before the MMIO write.
            flip_failed();
        }
    }
}
static void gpu_shutdown(void){
    flip_irq_stop();
    channel_cancel(&gpu.flip,gpu.pending);gpu.pending=0;
    timer_cancel(&gpu.confirm);timer_cancel(&gpu.latch);
    if(trial.phase)mode_end();
    if(gpu.kind==GPU_BOCHS&&bochs_matches(&gpu_fb[0].mode,gpu.front)&&
       (bochs_boot.width!=screen.width||bochs_boot.height!=screen.height)&&
       bochs_program(&bochs_boot))gpu_fb[0].mode=bochs_boot;
    if(gpu.distance){
        if(gpu.kind==GPU_BOCHS)bochs_present(0);
        else if(gpu.pipe>=0&&skl_flip_capable(gpu.regs,gpu.pipe,&gpu_fb[0].mode,0))
            skl_flip(gpu.regs,gpu.pipe,0);
        surface->scratch=NULL;
    }
    screen=gpu_fb[0].mode;outputs.count=0;surface->valid=0;raster_origin=0;
}
static void gpu_start(void){
    gpu.boot_height=screen.height;
    gpu.confirm.fire=gpu_recheck;gpu.latch.fire=gpu_latched;
    gpu.pipe=-1;
    uint64_t distance=0;
    for(Device *d=pci_first(PCI_DISPLAY);d;d=pci_next(d)){
        if(intel_start(d)){gpu.device=d;intel_back(&distance);break;}
        if(gpu_count==1&&bochs_start(d,&distance)){gpu.device=d;gpu.kind=GPU_BOCHS;break;}
    }
    if(!monitor_revision)gpu_inventory();
    const char *name=gpu_name(gpu.device);
    gpu_bind((GpuBackend){.name=name?name:"Linear framebuffer",.begin=gpu_begin,
        .switching=gpu_switching,.present=gpu_present,.shutdown=gpu_shutdown});
    if(!distance)return;
    uint64_t back=(uintptr_t)screen.pixels+distance;
    if(back<distance||back>UINTPTR_MAX-frame_bytes())return;
    if(!display_mapping(back,frame_bytes(),0))return;
    // One extra compact command list, allocated only when flipping is
    // possible. Each scanout page remembers its own previous scene.
    surface->scratch=(void *)(uintptr_t)pages_get((sizeof(SceneList)+4095)/4096,0);
    if(surface->scratch){gpu.distance=distance;graphics.features|=GPU_FLIP;}
}
