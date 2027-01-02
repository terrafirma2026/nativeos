// Single foreground core. A board supplies its input sources, clock and
// interrupt mask. Shared code owns desktop work, sampling and deadlines.
static const CpuTopology *hw_topology(void){return &cpu_topology;}
static unsigned hw_load(unsigned i){return panel.trace[i][HISTORY-1];}
static int ui_frequency(unsigned target){(void)target;return 0;}
static int ui_keys(char *out){*out=0;return 0;}
void *native_pages(unsigned n){return (void *)(UINTN)pages_get(n,0);}
void native_release(void *p){pages_put((UINTN)p);}
#include "inference/engine.h"
#include "services/reports/model.h"
void directory_turn(void){device_turn();}
static unsigned ready_ui;
volatile unsigned foreground_irqs;
static unsigned turn_irqs;
static inline int foreground_due(void){
    return timers.head&&timer_near(ticks());
}
static void display_settings_open(void);
static inline void display_settings_turn(void);
static void foreground_open(void){
    display_settings_open();
    places_start();
    desktop_start();
    desktop_draw();
    live_frames=ready_ui=1;
}
static void foreground_time(unsigned h,unsigned m){
    desk.time[0]='0'+h/10;desk.time[1]='0'+h%10;desk.time[2]=':';
    desk.time[3]='0'+m/10;desk.time[4]='0'+m%10;desk.time[5]=0;
}
static void board_metrics(void);
static void ui_metrics(void){
    panel.ram[HISTORY-1]=ram_in_use();
    panel.ram_free=available;
    desk.up=ui_ms()/1000;
    board_metrics();
    volume_space(0,panel.total,panel.available);
}
static int ui_pending(void){
    return (refresh||desk.pending)&&ready_ui&&!desktop_job.run;
}
// Called with interrupts masked. A notification during this turn may
// belong to a queue we have already serviced.
static inline int foreground_pending(void){
    return turn_irqs!=foreground_irqs||ui_pending()||infer_ready();
}
static void foreground_sample(uint64_t *last,uint64_t *idle){
    uint64_t now=ticks(),elapsed=now-*last;
    unsigned load=elapsed>*idle?100-(*idle*100/elapsed):0;
    *last=now;*idle=0;
    for(unsigned j=1;j<HISTORY;j++)panel.ram[j-1]=panel.ram[j];
    trace_load(&panel,0,load);
#ifdef NATIVE_ARM64
    sample_workers(elapsed);
#endif
    if(panel.points<HISTORY)panel.points++;
    mouse_rates(now);
    char previous=desk.time[4];
    ui_metrics();
    int charts=desktop_charts();
    if(charts)task_sample(now);
    if(charts||desk.time[4]!=previous||shown(APP_SETTINGS))desk.dirty=1;
}
static inline void foreground_events(void){
    turn_irqs=foreground_irqs;
    if(timers.head)timer_dispatch(ticks());
    usb_service();
    audio_service();
    if(infer_ready()&&!foreground_due())infer_turn();
}
static inline void foreground_io(void){
    if(io_live()){
        Engine turn={ticks(),INT64_MAX};
        io_advance(&turn);
    }
}
// Coalesce RTC and timer samples while the desktop is parked on I/O.
static inline void foreground_desktop(uint64_t *last,uint64_t *idle){
    display_settings_turn();
    if(!ui_pending())return;
    if(refresh){
        refresh=0;
        foreground_sample(last,idle);
    }
    task_start(&desktop_job,&desktop_job,desktop_tick);
}
static inline uint64_t foreground_delay(uint64_t now,uint64_t limit){
    limit=io_window(now,timer_delay(now,limit));
    return audio_delay(now,usb_window(now,limit,0));
}
