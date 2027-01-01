// Shared desktop geometry for controllers with independent scanouts.
static void output_changed(void){
    if(!desk.showing)return;
    display_reflow();
    Damage p=desktop_primary();
    panel.mx=p.x+p.w/2;panel.my=p.y+p.h/2;
    surface->valid=0;
    if(shown(APP_SETTINGS))device_sync();
}
static int output_arrange(const UiMonitor *out,unsigned n){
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
static void output_attach(MonitorList *list,unsigned id,unsigned idx,const char *name,unsigned hz){
    if(list->count>=DISPLAY_MAX)return;
    unsigned n=list->count++;
    UiMonitor *m=list->monitors+n;
    m->id=id;list->index[n]=idx;
    copy_text(m->name,sizeof m->name,name);
    if(idx>=gpu_count)return;
    m->width=gpu_fb[idx].mode.width;m->height=gpu_fb[idx].mode.height;m->hz=hz;
    m->active=1;
    for(unsigned j=0;j<n;j++)if(list->index[j]==idx)m->mirrored=1;
    m->selectable=!m->mirrored;
}
static void output_unrouted(MonitorList *list){
    // No verified independent destination. Keep the boot framebuffer
    // writable for recovery without inventing a connected monitor.
    for(unsigned i=0;i<list->count;i++){
        UiMonitor *m=list->monitors+i;
        m->active=m->primary=m->mirrored=m->selectable=0;
    }
    connected=*list;outputs.count=0;screen=gpu_fb[0].mode;monitor_revision++;
}
