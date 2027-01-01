// A connector can be present without a plane. A plane can feed two
// connectors. Only independent, validated scanouts own desktop pixels.
static struct {Display mode;} gpu_fb[BOARD_OUTPUTS];
static unsigned gpu_count,arm_seen,arm_slot[BOARD_OUTPUTS],arm_unassigned;
#include "layout.h"
#include "arrange.h"

static void arm_rescan(void){
    MonitorList next={0};
    arm_seen=arm_port_revision;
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
    // Late monitor identification must never rearrange an existing desktop.
    if(connected.count==next.count&&monitor_revision){
        unsigned i=0;
        for(;i<next.count;i++)if(connected.monitors[i].id!=next.monitors[i].id||
                                  connected.index[i]!=next.index[i])break;
        if(i==next.count){
            for(i=0;i<next.count;i++)
                copy_text(connected.monitors[i].name,sizeof next.monitors[i].name,next.monitors[i].name);
            monitor_revision++;
            desk.dirty=1;
            return;
        }
    }
    if(!default_layout(&next))output_unrouted(&next);
    output_changed();
}
static void arm_surfaces(int visible){
    gpu_fb[0].mode=screen;
    gpu_count=1;
    arm_unassigned=visible;
    if(arm_extra.pixels){gpu_fb[gpu_count++].mode=arm_extra;arm_unassigned|=2;}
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
    arm_rescan();
}
static int ui_arrange(const UiMonitor *list,unsigned n){
    return list&&!desk.frame&&arm_seen==arm_port_revision&&n>=2&&output_arrange(list,n);
}
static void ui_detect(void){board_detect();}
static unsigned ui_modes(unsigned id,UiMode *out,unsigned *current){
    for(unsigned i=0;i<connected.count;i++){
        const UiMonitor *m=connected.monitors+i;
        if(m->id!=id||!display_independent(m))continue;
        *out=(UiMode){m->width,m->height,0};
        *current=0;
        return 1;
    }
    return 0;
}
