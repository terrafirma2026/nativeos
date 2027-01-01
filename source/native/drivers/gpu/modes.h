// Only the active output driver supplies timings. The UI selects a tuple
// from a revisioned snapshot, never a raw clock, address or register.
#include "intel/modes.h"
enum { MODE_IDLE,MODE_SET,MODE_TEST,MODE_UNDO };
static struct {
    unsigned id,revision,count;
    GpuTiming mode[UI_MODE_MAX];
} choices;
static struct {
    NativeTimer timer;
    uint64_t deadline,start;
    unsigned phase,due,index,scale,monitor,millihz,restoring;
    Display before,after;
    MonitorList previous,next;
    SklModeset intel;
    SceneList *scratch;
} trial;
static int gpu_switching(void){return trial.phase==MODE_SET||trial.phase==MODE_UNDO;}
static unsigned ui_mode_trial(void){
    if(!trial.phase||trial.restoring)return 0;
    if(gpu_switching())return 15;
    uint64_t now=ticks();
    return tick_before(now,trial.deadline)?1+(trial.deadline-now-1)/hz:1;
}
static int mode_output(unsigned id){
    for(unsigned i=0;i<connected.count;i++){
        const UiMonitor *m=connected.monitors+i;
        if(id!=m->id||!m->selectable||!display_independent(m)||connected.index[i]>=gpu_count)continue;
        for(unsigned j=0;j<connected.count;j++)
            if(i!=j&&connected.index[i]==connected.index[j])return -1;
        return (int)i;
    }
    return -1;
}
static int same_routes(unsigned mask,const int *routes){
    return mask==gpu.mask&&!__builtin_memcmp(routes,gpu.route,sizeof gpu.route);
}
static int mode_routes_live(void){
    int routes[5];
    return !gpu.regs||(gpu.mask!=UINT32_MAX&&same_routes(skl_ports(gpu.regs,routes),routes));
}
static Display mode_surface(unsigned idx,const GpuTiming *t){
    Display d=gpu_fb[idx].mode;
    d.width=t->width;d.height=t->height;
    if(gpu.kind==GPU_BOCHS)
        d.pitch=d.width==bochs_boot.width&&d.height==bochs_boot.height?bochs_boot.pitch:d.width;
    return d;
}
static int mode_supported(unsigned idx,const GpuTiming *t,SklModeset *tx){
    if(t->width<640||t->height<360)return 0;
    Display d=mode_surface(idx,t);
    if(gpu.kind==GPU_BOCHS)return !idx&&!gpu.failures&&bochs_fits(&d);
    // This backend preserves the firmware stride and the original GGTT
    // extent, even when the GOP aperture includes more address space.
    if(gpu.kind!=GPU_INTEL||gpu.generation||gpu.pipe<0||idx||!gpu.device||
       !skylake_programmable(gpu.device->id)||gpu.failures||d.height>gpu.boot_height)return 0;
    uint64_t bytes=(uint64_t)d.pitch*d.height*4;
    if(bytes>gpu_fb[idx].bytes||(gpu.distance&&bytes>gpu.distance)||
       (gpu.capacity&&bytes>gpu.capacity))return 0;
    return skl_mode_prepare(tx,gpu.regs,gpu.pipe,&gpu_fb[idx].mode,t)&&
           tx->surface==gpu.front*gpu.distance&&
           display_mapping((uintptr_t)d.pixels+tx->surface,bytes,0);
}
static void mode_offer(unsigned idx,GpuTiming t){
    if(choices.count>=UI_MODE_MAX)return;
    for(unsigned i=0;i<choices.count;i++){
        const GpuTiming *p=choices.mode+i;
        if(p->width==t.width&&p->height==t.height&&timing_millihz(p)==timing_millihz(&t))return;
    }
    SklModeset check;
    if(mode_supported(idx,&t,&check))choices.mode[choices.count++]=t;
}
static unsigned ui_modes(unsigned id,UiMode *out,unsigned *current){
    int slot=mode_output(id);
    if(!current||!out||slot<0||gpu_switching()||gpu.kind==GPU_LINEAR||gpu.kind==GPU_VIRTIO)return 0;
    if(gpu.pending){gpu.relist=1;desk.dirty=1;return 0;}
    unsigned idx=connected.index[slot];
    const Display *d=&gpu_fb[idx].mode;
    choices.id=id;choices.revision=monitor_revision;choices.count=1;
    choices.mode[0]=(GpuTiming){.width=d->width,.height=d->height};
    *current=0;
    if(gpu.kind==GPU_BOCHS){
        // DISPI has no refresh register. Filter common sizes by the live
        // VRAM and page mapping. Include unusual firmware sizes as well.
        static const uint16_t sizes[][2]={
            {640,480},{800,600},{1024,768},{1152,864},{1280,720},{1280,800},
            {1280,960},{1280,1024},{1360,768},{1440,900},{1600,900},{1600,1200},
            {1680,1050},{1920,1080},{1920,1200},{2048,1152},{2560,1440},
            {2560,1600},{3440,1440},{3840,2160}
        };
        if(!bochs_matches(d,gpu.front)||!bochs_fits(d))return 0;
        mode_offer(idx,(GpuTiming){.width=bochs_boot.width,.height=bochs_boot.height});
        for(unsigned i=0;i<sizeof sizes/sizeof sizes[0];i++)
            mode_offer(idx,(GpuTiming){.width=sizes[i][0],.height=sizes[i][1]});
    }else{
        if(id<16||id>20||!mode_routes_live()||
           !skl_mode_current(gpu.regs,gpu.route[id-16],d,choices.mode))return 0;
        if(!gpu.generation){
            const GpuTimings *list=gpu_timings+idx;
            for(unsigned i=0;i<list->count;i++)mode_offer(idx,list->mode[i]);
        }
    }
    for(unsigned i=0;i<choices.count;i++){
        const GpuTiming *t=choices.mode+i;
        out[i]=(UiMode){t->width,t->height,timing_millihz(t)};
    }
    return choices.count;
}
// Validate the resulting desktop before touching the controller. Keep
// anchored neighbours touching the resized screen, or decline the change.
static int mode_layout(unsigned slot){
    MonitorList *list=&trial.next;
    *list=trial.previous;
    UiMonitor *m=list->monitors+slot;
    int dw=(int)trial.after.width-(int)m->width,dh=(int)trial.after.height-(int)m->height;
    int right=m->x+(int)m->width,bottom=m->y+(int)m->height;
    m->width=trial.after.width;m->height=trial.after.height;m->hz=0;
    GpuHead heads[DISPLAY_MAX];unsigned main=0;int w,h;
    gpu_fb[trial.index].mode=trial.after;
    int valid=build_layout(list,list->monitors,list->count,heads,&main,&w,&h);
    if(!valid){
        int x=0,y=0;
        for(unsigned i=0;i<list->count;i++){
            UiMonitor *p=list->monitors+i;
            if(p->x>=right)p->x+=dw;
            if(p->y>=bottom)p->y+=dh;
            if(p->primary){x=p->x;y=p->y;}
        }
        for(unsigned i=0;i<list->count;i++){
            list->monitors[i].x-=x;list->monitors[i].y-=y;
        }
        valid=build_layout(list,list->monitors,list->count,heads,&main,&w,&h);
    }
    gpu_fb[trial.index].mode=trial.before;
    return valid!=0;
}
static void mode_wake(NativeTimer *timer,uint64_t late){
    (void)timer;(void)late;
    trial.due=1;
}
static void mode_end(void){
    timer_cancel(&trial.timer);
    trial.phase=trial.due=0;
    if(trial.scratch){
        surface->scratch=trial.scratch;trial.scratch=NULL;
        surface->initialized=surface->valid=panel_valid=0;
    }
    desk.dirty=1;
}
static void mode_publish(int undo){
    MonitorList *list=undo?&trial.previous:&trial.next;
    Display d=undo?trial.before:trial.after;
    gpu_fb[trial.index].mode=d;
    if(gpu.kind==GPU_BOCHS){
        gpu.front=0;
        gpu.distance=(uint64_t)d.pitch*d.height*4;
    }
    if(undo||trial.restoring){
        if(undo)displays.scale=trial.scale;
        else gpu_fb[trial.index].hz=0;
        mode_end();
    }else{
        trial.phase=MODE_TEST;
        trial.deadline=ticks()+ticks_ms(15000);
        timer_at_ticks(trial.deadline,&trial.timer);
    }
    // Both layouts were validated with these exact surfaces. External
    // topology changes cancel the transaction before reaching this path.
    apply_layout(list,list->monitors,list->count);
    if(trial.restoring)recall_display(&connected);
    if(gpu.front)screen.pixels+=gpu.distance/4;
    surface->initialized=surface->valid=panel_valid=0;
    output_changed();
}
static void mode_fault(void){
    mode_end();
    gpu.failures++;gpu.generation++;
    surface->scratch=NULL;
    if(gpu.kind==GPU_INTEL){
        gpu.mask=UINT32_MAX;
        gpu_scan(1);
    }
    surface->valid=panel_valid=0;
    monitor_revision++;
}
static int mode_advance(void){
    int undo=trial.phase==MODE_UNDO;
    if(gpu.kind==GPU_BOCHS){
        if(!bochs_program(undo?&trial.before:&trial.after)){
            if(!undo&&bochs_program(&trial.before))mode_publish(1);
            else mode_fault();
            return 0;
        }
        mode_publish(undo);
        return 1;
    }
    uint64_t dt=ticks()-trial.start;
    uint64_t us=(dt/hz)*1000000+(dt%hz)*1000000/hz;
    int status=skl_mode_step(&trial.intel,us,undo);
    if(!status){
        timer_after_us(trial.intel.delay_us,&trial.timer);
        return 1;
    }
    if(status<0||!mode_routes_live()){mode_fault();return 0;}
    mode_publish(status==2);
    gpu_detect_later();
    return status==1||undo;
}
static int mode_request(unsigned id,unsigned choice,unsigned revision,int restoring){
    int slot=mode_output(id);
    if(slot<0||!clock_ready||!hz||desk.frame||desk.borrowed||trial.phase||channel_busy(&gpu.flip)||
       gpu.debouncing||gpu.restore||!choice||id!=choices.id||choice>=choices.count||
       revision!=monitor_revision||revision!=choices.revision||!mode_routes_live())return 0;
    unsigned idx=connected.index[slot];
    const GpuTiming *target=choices.mode+choice;
    if(gpu.kind==GPU_BOCHS&&!bochs_matches(&gpu_fb[idx].mode,gpu.front))return 0;
    if(!mode_supported(idx,target,&trial.intel))return 0;
    trial.index=idx;trial.previous=connected;trial.scale=displays.scale;
    trial.before=gpu_fb[idx].mode;trial.after=mode_surface(idx,target);
    if(!mode_layout(slot))return 0;
    trial.monitor=id;trial.millihz=timing_millihz(target);trial.restoring=restoring;
    if(gpu.kind==GPU_INTEL){
        trial.scratch=surface->scratch;
        surface->scratch=NULL;
    }
    trial.timer.fire=mode_wake;
    trial.start=ticks();trial.phase=MODE_SET;
    return mode_advance();
}
static int ui_try_mode(unsigned id,unsigned choice,unsigned revision){
    return mode_request(id,choice,revision,0);
}
static int ui_confirm_mode(int keep){
    if(trial.phase!=MODE_TEST||desk.frame||desk.borrowed)return 0;
    if(!mode_routes_live()||(gpu.kind==GPU_BOCHS&&!bochs_matches(&trial.after,gpu.front))){
        mode_fault();return 0;
    }
    if(keep&&tick_before(ticks(),trial.deadline)){
        mode_end();
        gpu_fb[trial.index].hz=0;
        save_mode(trial.monitor,trial.millihz);
        return 1;
    }
    timer_cancel(&trial.timer);
    trial.due=0;trial.phase=MODE_UNDO;
    return mode_advance()&&!keep;
}
static void gpu_service(void){
    if(desk.frame||desk.borrowed)return;
    trial.due=0;
    if(trial.phase==MODE_TEST)ui_confirm_mode(0);
    else if(gpu_switching())mode_advance();
}
