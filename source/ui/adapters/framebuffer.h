// Fixed scanout modes. Boards with multiple outputs share desktop layout.
#ifdef BOARD_OUTPUTS
#include "drivers/gpu/arm_layout.h"
static inline void framebuffer_update(void){
    if(arm_seen!=arm_port_revision)arm_rescan();
}
static int framebuffer_saveable(void){
    arm_layout_locked=1;
    if(arm_seen==arm_port_revision&&arm_identified(&connected))return 1;
    displays.message="Layout only applies this session. Monitor identity unavailable.";
    return 0;
}
static void framebuffer_open(void){
    if(arm_seen!=arm_port_revision)arm_rescan();
    else arm_recall(&connected);
}
#else
// A boot-only surface has geometry but no connector or EDID.
static struct {Display mode;} gpu_fb[1];
enum {gpu_count=1};
#include "drivers/gpu/layout.h"
static int recall_display(MonitorList *list);
static uint64_t monitor_sink(const MonitorList *list,unsigned i){(void)list;(void)i;return 0;}
static inline void framebuffer_update(void){}
static int framebuffer_saveable(void){return connected.count!=0;}
static void framebuffer_open(void){
    gpu_fb[0].mode=screen;
    MonitorList m={.count=1,.monitors={{.id=1,.active=1,.selectable=1,.primary=1,
        .width=screen.width,.height=screen.height,.name="Boot framebuffer"}}};
    if(!recall_display(&m))apply_layout(&m,m.monitors,1);
}
static int ui_arrange(const UiMonitor *out,unsigned count){return count==1&&out->primary;}
static void ui_detect(void){display_sync();}
#endif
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
static unsigned ui_mode_trial(void){return 0;}
static int ui_try_mode(unsigned id,unsigned c,unsigned rev){(void)id;(void)c;(void)rev;return 0;}
static int ui_confirm_mode(int keep){(void)keep;return 0;}
