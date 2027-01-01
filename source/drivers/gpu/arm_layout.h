// A connector can be present without a plane. A plane can feed two
// connectors. Only independent, validated scanouts own desktop pixels.
static struct {Display mode;} gpu_fb[BOARD_OUTPUTS];
static unsigned gpu_count,arm_seen,arm_slot[BOARD_OUTPUTS],arm_unassigned;
#include "layout.h"
#include "arrange.h"

static int recall_display(MonitorList *list);
// A completed restore or manual edit wins until the topology changes.
static int arm_layout_locked;
static uint64_t monitor_sink(const MonitorList *list,unsigned i){
    unsigned id=list->monitors[i].id;
    return id&&id<=BOARD_OUTPUTS?arm_ports[id-1].sink:0;
}
static int arm_identified(const MonitorList *list){
    if(!list->count)return 0;
    for(unsigned i=0;i<list->count;i++)
        if(list->monitors[i].id<=BOARD_OUTPUTS&&!monitor_sink(list,i))return 0;
    return 1;
}
static int arm_recall(MonitorList *list){
    if(arm_layout_locked||!arm_identified(list)||!recall_display(list))return 0;
    arm_layout_locked=1;
    return 1;
}
// New scanouts join between frames. Existing slot numbers stay stable
// so a queued graphics operation never changes physical destination.
#ifdef BOARD_SURFACES_CHANGED
static void BOARD_SURFACES_CHANGED(void);
#endif
static void arm_bind_surfaces(void){
    for(unsigned i=0;i<BOARD_OUTPUTS;i++){
        Display m=arm_ports[i].mode;
        arm_slot[i]=DISPLAY_MAX;
        if(!m.pixels||m.red_first!=screen.red_first)continue;
        unsigned j=0;
        while(j<gpu_count&&gpu_fb[j].mode.pixels!=m.pixels)j++;
        arm_unassigned&=~(1u<<j);
        if(j==gpu_count){
            if(j>=BOARD_OUTPUTS)continue;
            gpu_fb[gpu_count++].mode=m;
        }
        arm_slot[i]=j;
    }
}
static void arm_rescan(void){
    MonitorList next={0};
    arm_seen=arm_port_revision;
    arm_bind_surfaces();
#ifdef BOARD_SURFACES_CHANGED
    static unsigned bound;
    if(gpu_count>bound){
        bound=gpu_count;
        BOARD_SURFACES_CHANGED();
    }
#endif
    for(unsigned i=0;i<gpu_count;i++)if(arm_unassigned&(1u<<i)){
        char name[]="Boot framebuffer 1";
        name[17]+=(char)i;
        output_attach(&next,BOARD_OUTPUTS+1+i,i,name,0);
    }
    for(unsigned i=0;i<BOARD_OUTPUTS;i++){
        const ArmConnector *p=arm_ports+i;
        if(p->sensed?!p->present:!p->mode.pixels)continue;
        char name[32]="HDMI 0";
        name[5]+=(char)i;
        if(*p->model){name[6]=' ';copy_text(name+7,sizeof name-7,p->model);}
        output_attach(&next,i+1,arm_slot[i],name,0);
    }
    // Wait for every HDMI identity. Never replace an explicit edit with a late probe.
    if(connected.count==next.count&&monitor_revision){
        unsigned i=0;
        for(;i<next.count;i++)if(connected.monitors[i].id!=next.monitors[i].id||
                                  connected.index[i]!=next.index[i])break;
        if(i==next.count){
            if(arm_recall(&next)){output_changed();return;}
            for(i=0;i<next.count;i++)
                copy_text(connected.monitors[i].name,sizeof next.monitors[i].name,next.monitors[i].name);
            monitor_revision++;
            desk.dirty=1;
            return;
        }
    }
    arm_layout_locked=0;
    if(!arm_recall(&next)&&!default_layout(&next))output_unrouted(&next);
    output_changed();
}
static void arm_surfaces(int visible){
    gpu_fb[0].mode=screen;
    gpu_count=visible;
    arm_unassigned=visible;
    if(arm_extra.pixels){gpu_fb[gpu_count++].mode=arm_extra;arm_unassigned|=2;}
    arm_rescan();
}
static int ui_arrange(const UiMonitor *list,unsigned n){
    return list&&!desk.frame&&arm_seen==arm_port_revision&&n>=2&&output_arrange(list,n);
}
static void ui_detect(void){board_detect();}
