#include "remote.h"
static int remote_join(void *ctx,Engine *e){
    (void)ctx;(void)e;
    return remote_job.run?IO_PENDING:IO_DONE;
}
void lab_async_drain(void){
    // Drain a pending transfer before releasing its session stack.
    if(remote_job.run&&io_await(remote_join,NULL,NULL)!=IO_DONE)
        stop("Command drain failed");
    remote_call.ready=0;
}

static void power_cancel(const char *reason){
    power_prompt(power_pending);
    power_dialog.error=reason;
    desk.dirty=1;
    usb_closing=power_pending=power_active=0;
}
// Borrow the idle desktop stack for the driver drain only. The foreground
// takes over once task_step has returned and io_advance has unlinked us.
static __attribute__((cold)) void power_action(void){
    if(!usb_flush_all()){
        power_cancel("USB flush failed. Power action cancelled.");
        return;
    }
    desktop_quiesce();
    note("Closing storage");
    const char *error=drivers_stop();
    if(error){power_failed(error);return;}
    power_active=POWER_POSTED;
}
static void power_service(void){
    if(power_active&&power_active!=POWER_CLOSING){
        if(power_active==POWER_POSTED)power_handoff();
        else if(power_active==POWER_EXPIRED)power_failed("Reset timed out. Power cycle.");
        return;
    }
    // Drain completions even when topology changes and new opens are fenced.
    usb_closing=1;
    usb_service();
    if(power_active)return;
    if(desktop_job.run||remote_job.run||remote_call.ready||
       !drivers_idle()){
        if(!tick_before(ticks(),power_deadline))
            power_cancel("Device busy. Power action cancelled.");
        return;
    }
    if(pending_settings.power_error){
        pending_settings.power_error=0;
        power_cancel("Settings save failed. Power action cancelled.");
        return;
    }
    if(!nv_workers_idle()&&tick_before(ticks(),power_deadline)&&nv_review_workers(power_deadline))return;
    if(!ws_all_idle()||!nv_power_idle()){
        power_cancel("Storage busy. Power action cancelled.");
        return;
    }
    if(!module_shutdown()){
        power_cancel("Driver service busy. Power action cancelled.");
        return;
    }
    if(!task_start_pages(&desktop_job,&desktop_job,power_action,32)){
        power_cancel("Power task unavailable. Try again.");
        return;
    }
    elapsed_quiesce();
    sandbox_stop();
    power_active=POWER_CLOSING;
}

static inline int catalogue_ready(void){
    return web_state==WEB_READY&&!desktop_job.run&&!desk.frame&&!store_busy&&ws_idle()&&!gpu_switching();
}
static inline int desktop_runnable(void){
    if(!desk.pending||gpu_switching())return 0;
    if(desk.frame)return 1;
    if(desktop_job.run)return desk.action==ACTION_READY;
    return desk.action||(desk.media&&ws_idle())||(desk.dirty&&desk.showing&&!gpu.pending);
}
static inline void desktop_service(void){
    if(desk.frame){desktop_resume();return;}
    if(desktop_job.run){
        // Try the safe prefix once. Leave the rest to the owner without
        // rechecking the same blocked event on every network interrupt.
        if(!desktop_progress())desk.action=ACTION_HELD;
        return;
    }
    if((desk.action||desk.media||sound.listening)&&
       task_start_pages(&desktop_job,&desktop_job,desktop_tick,32))return;
    desktop_tick();
}
