// Only the foreground schedules or cancels. Zero-initialize before first use.
// A timer belongs to its caller until cancelled
// or fired. Store it in persistent memory, never on a returning stack frame.
#ifndef NATIVE_TIMER_H
#define NATIVE_TIMER_H
#include "queue.h"
#ifdef NATIVE_BSP_QUEUE
TimerQueue timers;
#else
static TimerQueue timers;
#endif
static TimerCallback worst_callback;
static NativeTimer wake_timer,command_wake;
static void timer_rearm(void);
// Measured budget for one ordinary foreground turn, in TSC ticks.
// Zero until the boot core has verified interrupt delivery.
static uint64_t turn_budget,draw_budget;
static inline int timer_near(uint64_t now){
    return timers.head&&(int64_t)(timers.head->due-now)<=(int64_t)draw_budget;
}

static int timer_cancel(NativeTimer *t){
    int rc=queue_cancel(&timers,t);
    if(rc==TIMER_CHANGED)timer_rearm();
    return rc!=0;
}
static int timer_set(uint64_t now,uint64_t due,NativeTimer *t){
    int rc=queue_set(&timers,now,due,t);
    if(rc==TIMER_CHANGED)timer_rearm();
    return rc!=0;
}
static inline int timer_at_ticks(uint64_t due,NativeTimer *t){
    return timer_set(ordered_time(),due,t);
}
static inline int timer_after_ticks(uint64_t delta,NativeTimer *t){
    uint64_t start=ordered_time();
    return delta<=INT64_MAX&&timer_set(start,start+delta,t);
}
static inline int wake_at_ticks(uint64_t when){return timer_at_ticks(when,&wake_timer);}
static inline int wake_in_ticks(uint64_t n){return timer_after_ticks(n,&wake_timer);}
static inline int wake_cancel(void){return timer_cancel(&wake_timer);}
#define TIMER_UNITS(unit) \
static inline int timer_after_##unit(uint64_t n,NativeTimer *t){ \
    uint64_t start=ordered_time(),delta=ticks_##unit(n); \
    return hz&&delta<=INT64_MAX&&timer_set(start,start+delta,t); \
} \
static inline int wake_in_##unit(uint64_t n){return timer_after_##unit(n,&wake_timer);}
TIMER_UNITS(ns)
TIMER_UNITS(us)
TIMER_UNITS(ms)
TIMER_UNITS(seconds)
#undef TIMER_UNITS

static int timer_fire(uint64_t now){
    queue_batch(&timers,now);
    timer_rearm();
    int result=queue_run_tracked(&timers,ordered_time,&worst_callback);
    // A direct command can finish before this turn starts. Publish its
    // wake on retirement, when the owner is free to arm the next request.
    if(command_wake.mode==TIMER_DIRECT&&!command_wake.queue){
        timers.woke=1;
        return TIMER_WOKE;
    }
    return result;
}
static inline int timer_dispatch(uint64_t now){
    return queue_due(&timers,now)?timer_fire(now):0;
}
static inline uint64_t timer_delay(uint64_t now,uint64_t cap){
    return queue_delay(&timers,now,cap);
}
#endif
