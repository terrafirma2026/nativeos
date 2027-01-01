#ifdef BOARD_OUTPUTS
static unsigned display_adapter(void){return BOARD_DISPLAY_ADAPTER;}
#else
static unsigned display_adapter(void){return gpu.device?gpu.device->id:0;}
static uint64_t monitor_sink(const MonitorList *list,unsigned i){
    unsigned k=list->index[i];
    return !gpu.generation&&k<gpu_count?gpu_sink_id[k]:0;
}
#endif
static const SavedMonitor *profile_entry(const DisplayProfile *p,unsigned id){
    for(unsigned i=0;i<p->count;i++)if(p->entry[i].id==id)return p->entry+i;
    return NULL;
}
// Match connector IDs, never enumeration order. Replug invalidates the
// firmware EDID. Only the live driver can authorize a timing change.
static int matching_profile(const MonitorList *list,int geometry){
    if(!list->count)return -1;
    for(unsigned j=0;j<DISPLAY_PROFILES;j++){
        const DisplayProfile *p=preferences.profile+j;
        if(p->adapter!=display_adapter()||p->count!=list->count)continue;
        unsigned i=0;
        for(;i<list->count;i++){
            const UiMonitor *m=list->monitors+i;
            const SavedMonitor *e=profile_entry(p,m->id);
            uint64_t sink=monitor_sink(list,i);
            if(!e)break;
            // A layout edited after hotplug has no trusted EDID until
            // startup. Only reuse coordinates on identical live geometry.
            if(e->sink!=sink&&(!geometry||(e->sink&&sink)||m->width!=e->w||m->height!=e->h))break;
        }
        if(i==list->count)return (int)j;
    }
    return -1;
}
static int find_display(const MonitorList *list){return matching_profile(list,0);}
static int recall_display(MonitorList *list){
    int index=matching_profile(list,1);
    if(index<0)return 0;
    const DisplayProfile *p=preferences.profile+index;
    UiMonitor request[DISPLAY_MAX];
    for(unsigned i=0;i<list->count;i++){
        UiMonitor m=list->monitors[i];
        const SavedMonitor *e=profile_entry(p,m.id);
        if(!e||m.width!=e->w||m.height!=e->h)return 0;
        m.x=e->x;m.y=e->y;m.primary=m.id==p->main;
        request[i]=m;
    }
    if(!apply_layout(list,request,list->count))return 0;
    displays.scale=p->scale;
    return 1;
}
// Called only for explicit layout/scale edits or after Keep. Sound, clock
// and CPU saves never snapshot an unconfirmed display trial.
static void capture_display(unsigned kept,unsigned millihz){
#ifdef BOARD_OUTPUTS
    (void)kept;(void)millihz;
    arm_layout_locked=1;
    if(portable_live())return;
    if(arm_seen!=arm_port_revision||!arm_identified(&connected)){
        displays.message="Layout only applies this session. Monitor identity unavailable.";
        return;
    }
#else
    if(!connected.count||trial.phase)return;
#endif
    int index=find_display(&connected);
    DisplayProfile p={.adapter=display_adapter(),.count=connected.count,.scale=displays.scale};
    for(unsigned i=0;i<p.count;i++){
        const UiMonitor *m=connected.monitors+i;
        SavedMonitor *e=p.entry+i;
        *e=(SavedMonitor){.id=m->id,.x=m->x,.y=m->y,.w=m->width,.h=m->height,
                          .sink=monitor_sink(&connected,i)};
        if(m->primary)p.main=m->id;
#ifndef BOARD_OUTPUTS
        if(!display_independent(m))continue;
        if(kept==m->id){
            // 1 encodes an explicit size with device-controlled refresh.
            if(e->sink||gpu.kind==GPU_BOCHS)e->rate=millihz+1;
            else displays.message="Mode kept for this session. Monitor identity unavailable.";
        }else if(index>=0){
            const SavedMonitor *old=profile_entry(preferences.profile+index,m->id);
            if(old&&old->w==e->w&&old->h==e->h)e->rate=old->rate;
        }
#endif
    }
    if(!valid_profile(&p))return;
    // Most recently edited layout first. A temporary dock or unplugged
    // monitor never erases the settings for the other configuration.
    if(index<0)index=DISPLAY_PROFILES-1;
    for(int i=index;i>0;i--)preferences.profile[i]=preferences.profile[i-1];
    preferences.profile[0]=p;
    settings_changed_later();
}
static void save_display(void){capture_display(0,0);}
#ifndef BOARD_OUTPUTS
static void save_mode(unsigned id,unsigned millihz){capture_display(id,millihz);}

// Execute only once at startup. Resolve the saved tuple through the live
// driver, including the same capability and layout checks as manual Apply.
// The current modesetting drivers support one active output at a time.
static void restore_display(void){
    int index=find_display(&connected);
    if(!gpu.generation&&connected.count==1&&index>=0&&index==matching_profile(&connected,1)){
        const SavedMonitor *e=preferences.profile[index].entry;
        if(e->rate&&(e->sink||gpu.kind==GPU_BOCHS)){
            UiMode modes[UI_MODE_MAX];unsigned current=0;
            unsigned count=ui_modes(e->id,modes,&current);
            for(unsigned j=0;j<count;j++){
                if(modes[j].width!=e->w||modes[j].height!=e->h||modes[j].millihz!=e->rate-1)continue;
                if(j!=current&&mode_request(e->id,j,monitor_revision,1))return;
                break;
            }
        }
    }
    if(recall_display(&connected))output_changed();
}
#endif
