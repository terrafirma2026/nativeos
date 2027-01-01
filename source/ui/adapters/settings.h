// Single foreground owner. Clients update only their preference fields.
// The timer publishes work, never performs disk I/O or calls a driver.
#include "settings_file.h"
extern int ws_ready(void);
extern void ws_save_begin(void),ws_save_end(void);
typedef struct {
    NativeTimer timer;
    unsigned dirty;
    volatile unsigned due;
    unsigned retries,frequency,sequence,power_error;
    uint64_t confirm_until;
} PendingSettings;
static PendingSettings pending_settings;
static TIMER_IRQ_FN void settings_wake(NativeTimer *t,uint64_t late){
    (void)t;(void)late;
    pending_settings.due=1;
}
static void settings_changed_later(void){
    pending_settings.dirty=1;pending_settings.retries=0;
    pending_settings.timer.fire=settings_wake;
    pending_settings.timer.mode=TIMER_DIRECT;
    if(!pending_settings.due)timer_after_ms(250,&pending_settings.timer);
}
#ifndef BOARD_DISPLAY_ADAPTER
static void save_desktop(void){
    // Absence of the optional wallpaper is not a request to disable it.
    if(desk.wall)preferences.solid=!!desk.solid;
    preferences.clock_off=!!desk.clock_off;
    preferences.pointer_step=panel.pointer_step;
    preferences.blank_minutes=desk.blank_minutes;
    settings_changed_later();
}
static void save_sound(void){
    preferences.audio=sound_preferences;
    settings_changed_later();
}
static void save_frequency(unsigned target){
    pending_settings.frequency=target;
    pending_settings.sequence=speed_sequence;
    pending_settings.confirm_until=ticks()+ticks_ms(100);
    settings_changed_later();
}
#endif
#include "display_store.h"

static void settings_load(void){
    timer_cancel(&pending_settings.timer);
    pending_settings=(PendingSettings){0};
#ifndef BOARD_DISPLAY_ADAPTER
    gpu.restore=0;
#endif
    preferences=(Preferences){0};
    panel.pointer_step=0;
    settings_sequence=settings_last_crc=0;
    settings_warning=NULL;
    if(!ws_ready()||!ws_idle())return;
    SettingsRecord records[2];int state[2];
    ws_save_begin();
    int latest=settings_latest(records,state);
    ws_save_end();
    if(latest<0){
        if(latest==-2||state[0]<0||state[1]<0)
            settings_warning="No usable settings file. Using startup defaults.";
        return;
    }
    settings_accept(records+latest);
    preferences=records[latest].value;
#ifndef BOARD_DISPLAY_ADAPTER
    if(preferences.profile[0].count)gpu.restore=1;
    desk.clock_off=preferences.clock_off;
    panel.pointer_step=preferences.pointer_step;
    desk.blank_minutes=preferences.blank_minutes;
    change_wall(preferences.solid);
    sound_preferences_load(&preferences.audio);
    if(preferences.mhz&&preferences.cpu==cpu_leaf(1,0).a){
        uint32_t state_cpu[4]={0};
        // All existing CPU, platform, capability and readback guards
        // remain in effect. A restore never queues another preference save.
        if(apply_frequency(preferences.mhz,state_cpu))desk.last_target=state_cpu[0];
    }
#endif
    desk.dirty=1;
}
static void settings_flush(void){
    timer_cancel(&pending_settings.timer);
    pending_settings.due=0;
    if(!pending_settings.dirty)return;
    int missed=0;
#ifndef BOARD_DISPLAY_ADAPTER
    unsigned target=pending_settings.frequency;
    if(target){
        if(pending_settings.sequence==speed_sequence&&speed_confirmed(target/100)==cpu_topology.count){
            preferences.cpu=cpu_leaf(1,0).a;
            preferences.mhz=target;
        }else if(tick_before(ticks(),pending_settings.confirm_until)){
            timer_at_ticks(pending_settings.confirm_until,&pending_settings.timer);
            return;
        }else missed=1;
        pending_settings.frequency=0;
    }
#endif
    // A suspended disk write can overlap a new request. Keep its immutable
    // copy on the task stack and leave any newer dirty flag intact.
    Preferences snapshot=preferences;
    pending_settings.dirty=0;
    int ok=0;
    if(ws_ready()&&ws_idle()){
        ws_save_begin();
        ok=settings_commit(&snapshot);
        ws_save_end();
    }
    if(!ok&&!pending_settings.dirty&&!power_pending&&ws_ready()&&pending_settings.retries++<2){
        pending_settings.dirty=1;
        timer_after_ms(750,&pending_settings.timer);
        return;
    }
    pending_settings.power_error=power_pending&&(!ok||missed);
    settings_warning=!ok?"Settings could not be saved. Check the workspace.":
                     missed?"CPU request was not confirmed on every core. Previous setting retained.":NULL;
    desk.dirty=1;
}
// Reuse the desktop's handle and resumable stack. No third filesystem
// client, periodic polling, or writes on the interrupt/renderer stack.
static int settings_dispatch(void){
    if(!pending_settings.dirty||desktop_job.run||desk.borrowed)return 0;
    if(!pending_settings.due){
        if(!power_pending)return 0;
#ifndef BOARD_DISPLAY_ADAPTER
        if(pending_settings.frequency&&tick_before(ticks(),pending_settings.confirm_until)&&
           speed_confirmed(pending_settings.frequency/100)!=cpu_topology.count){
            timer_at_ticks(pending_settings.confirm_until,&pending_settings.timer);
            return 1;
        }
#endif
    }
    if(task_start_pages(&desktop_job,&desktop_job,settings_flush,32))return 1;
    // The task queue may be temporarily full. Never take over its caller.
    pending_settings.due=0;
    if(pending_settings.retries++>=2){
        // A power request can exhaust retries before the last alarm fires.
        timer_cancel(&pending_settings.timer);
        pending_settings.dirty=0;
        pending_settings.power_error=!!power_pending;
        settings_warning="Settings save could not start. Try again.";
        desk.dirty=1;
        return 0;
    }
    timer_after_ms(1,&pending_settings.timer);
    return 1;
}

#ifdef BOARD_DISPLAY_ADAPTER
static void display_settings_open(void){
    if(!portable_live())settings_load();
    framebuffer_open();
}
static inline void display_settings_turn(void){
    if(!ready_ui||desktop_job.run||desk.frame)return;
    framebuffer_update();
    if(pending_settings.dirty)settings_dispatch();
}
static int settings_drain(void){
    if(!pending_settings.dirty)return 1;
    power_pending=1;
    settings_flush();
    power_pending=0;
    return !pending_settings.power_error;
}
#endif
