#ifndef LAB_UI_TELEMETRY_H
#define LAB_UI_TELEMETRY_H
static Panel panel;
static void desktop_draw(void);
static void desktop_tick(void);
static void ui_metrics(void);
static void desktop_start(void);
static int desktop_charts(void);
static void task_sample(uint64_t now);
static void refresh_devices(void);
static uint64_t chart_time,wait_ticks,busy_prev[CPU_LIMIT];
static unsigned refresh_status;
static uint64_t sample_worker(unsigned i){
    Worker w;
    if(!worker_snapshot(i,&w)){panel.job[i]=4;return 0;}
    uint64_t work=w.busy-busy_prev[i];
    busy_prev[i]=w.busy;
    panel.job[i]=w.active;
    return work;
}
static void sample_load(NativeTimer *timer,uint64_t late){
    uint64_t now=timer->due+late,elapsed=now-chart_time;
    timer_set(now,now+ticks_ms(200),timer);
    chart_time=now;
    for(unsigned i=0;i<cpu_topology.count;i++){
        uint64_t work=i?sample_worker(i):(elapsed>wait_ticks?elapsed-wait_ticks:0);
        loads[i]=work>=elapsed?100:(unsigned)((work*100+elapsed/2)/elapsed);
        trace_load(&panel,i,loads[i]);
    }
    for(unsigned j=1;j<HISTORY;j++)panel.ram[j-1]=panel.ram[j];
    panel.ram[HISTORY-1]=ram_in_use();panel.ram_free=available;
    if(panel.points<HISTORY)panel.points++;
    wait_ticks=0;
    if(desktop_charts()){
        task_sample(now);
        paint_charts=1;
    }
}
static void ui_update(void){
    cpu_monitor_sample(&panel.mhz,&panel.temperature);
    refresh_devices();
    ui_metrics();
}
static void ui_first_frame(void){
    desktop_start();
    panel.ram[HISTORY-1]=ram_in_use();panel.ram_free=available;
    desktop_draw();
}
#include "ui/adapters/network.h"
static void sample_status(NativeTimer *timer,uint64_t late){
    // Publish refresh work to the desktop. Timer callbacks only set flags.
    uint64_t now=timer->due+late;
    refresh_status=1;
#ifdef NATIVE_OUTPUT
    gpu_detect_later();
#endif
    timer_set(now,now+hz,timer);
}
static void ui_begin(void){
    static NativeTimer chart={.fire=sample_load},stats={.fire=sample_status};
    chart_time=ticks();wait_ticks=0;
    for(unsigned i=1;i<cpu_topology.count;i++)sample_worker(i);
    panel.ram[HISTORY-1]=ram_in_use();panel.ram_free=available;
    timer_set(chart_time,chart_time+ticks_ms(200),&chart);
    timer_set(chart_time,chart_time+hz,&stats);
    ui_update();
    desktop_draw();
}
#endif
