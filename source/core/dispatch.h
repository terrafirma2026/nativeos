#include "devices.h"
#include "clients.h"
// Check the same admission rule before dispatch and before sleeping.
// An alarm can fire while a driver borrows the stack. Retain its ready bit
// until the outer foreground is clear of both I/O ownership and deadlines.
static inline int app_ready(void){return elapsed.ready||sandbox_ready()||infer_ready();}
static inline int app_can_run(UINT64 now){
    return !executing&&!io_granted&&!pending_io&&
        !desk.borrowed&&!timers.dispatching&&!timers.woke&&
        (!timers.head||(INT64)(timers.head->due-now)>(INT64)turn_budget);
}
static int defer_turn(UINT64 now);
// Check the guard and the queue against one snapshot at each boundary.
// Keep one copy of the dispatch loop for the transport and ordinary turns.
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline,noclone))
#else
__attribute__((noinline))
#endif
static int engine_turn(int resume){
    // A wake-only timer has no callback to rearm it. Give its owner
    // this turn before starting a frame. Idle may be skipped on RX,
    // so only a fresh wake can defer service, never the wake latch.
    unsigned was_awake=timers.woke;
    UINT64 now=timers.head?ticks():0;
    if(resume&&defer_turn(now))return -1;
    int dispatched=timers.head?timer_dispatch(now):0;
    if(dispatched==TIMER_WOKE)return 1;
    device_advance(NULL,NULL,0);
    if(!was_awake&&timers.woke)return 1;
    if(!power_active&&(pending_settings.due||power_pending)){
        int saving=settings_dispatch();
        if(saving&&power_pending)return 0;
    }
    if(power_pending){power_service();return 0;}
    if(module_pending)module_irq_dispatch();
    int local_ready=sandbox_ready();
    int inference=infer_ready();
    if((elapsed.ready||local_ready||inference)&&app_can_run(timers.head?ticks():0)){
        // Alternate inference and UI, keeping one callback per turn.
        static unsigned last_local,last_infer;
        last_infer=inference&&(!last_infer||(!local_ready&&!elapsed.ready));
        if(last_infer)infer_turn();
        else if(local_ready&&(!elapsed.ready||!last_local)){
            sandbox_dispatch();last_local=1;
        }else{
            elapsed_dispatch();last_local=0;
        }
        if(timers.head){
            now=ticks();
            if(!tick_before(now,timers.head->due)){
                if(timers.head==&command_wake)return 1;
                if(!dispatched)dispatched=timer_dispatch(now);
                if(dispatched==TIMER_WOKE)return 1;
            }
        }
    }
    if(device_streams(was_awake))return 1;
    if(refresh_status){
        // A callback can expose a closer deadline than the one at entry.
        // Leave the refresh queued until there is room to sample devices.
        if(resume&&DISPLAY_DUE())goto deadlines;
        refresh_status=paint_charts=0;
        ui_update();
        desk.dirty=1;
        if(!was_awake&&timers.woke)return 1;
    }else if(paint_charts){
        paint_charts=0;
        desk.dirty=1;
    }
    if(catalogue_ready()&&!task_start_pages(&desktop_job,&desktop_job,web_commit,32)){
        web_state=WEB_IDLE;
        web_info("Update cancelled. Insufficient RAM to verify the catalogue.");
    }
    // New frames can read GPU registers before the first drawing slice.
    // Resumed frames already check the deadline at the slice boundary.
    if(desktop_runnable()&&(desk.frame||!resume||!DISPLAY_DUE()))desktop_service();
    if(!was_awake&&timers.woke)return 1;
deadlines:
    // A callback may have become due ahead of the waiting command during
    // a device turn. Keep the limit of one callback batch per dispatch.
    if(!timers.head)return 0;
    now=ticks();
    if(!tick_before(now,timers.head->due)){
        if(timers.head==&command_wake)return 1;
        if(dispatched)return 0;
        if(timer_dispatch(now)==TIMER_WOKE)return 1;
        if(!resume||!timers.head)return 0;
        now=ticks(); // Callbacks can change both the head and the time left.
    }
    return resume&&!power_active&&defer_turn(now)?-1:0;
}
static int engine_dispatch(void){return engine_turn(0);}
static UINT64 engine_delay(UINT64 now,UINT64 until,UINT64 lease_due){
    if(timers.woke){timers.woke=0;return 0;}
    // The final timer batch may have advanced a flip or woken link training
    // after this turn's display service. Only runnable work prevents idle.
    if(power_runnable()||remote_call.ready||trial.due||
       (pending_settings.due&&!power_active&&!desktop_job.run))return 0;
    if(!power_pending){
        if(module_pending||refresh_status||paint_charts)return 0;
        if(__builtin_expect(app_ready(),0)&&app_can_run(now))return 0;
        if(web_state==WEB_PENDING||catalogue_ready()||desktop_runnable())return 0;
    }
    Engine e={now,timer_delay(now,hz)};
    engine_due(&e,until);
    engine_due(&e,lease_due);
    return device_delay(now,e.delay,0);
}
// All core 0 waits, including suspended I/O, use the same IRQ path.
static void engine_idle(UINT64 start,UINT64 delay,int network){
    if(!delay)return;
    if(network){
        delay=ether_delay(start,delay);
        // A latched status bit may need acknowledgement even when the last
        // RX descriptor has already returned to hardware.
        if(!delay){transport_due=0;return;}
    }
    if(!clock_ready){
        // The delivery probe itself cannot rely on an interrupt.
        __asm__ volatile("pause");
        probe_waits++;
        return;
    }
    UINT64 elapsed=clock_wait(start,delay);
    if(elapsed){idle_ticks+=elapsed;wait_ticks+=elapsed;idle_waits++;}
}
static void engine_wait(UINT64 until,int network){
    UINT64 now=ticks();
    engine_idle(now,engine_delay(now,until,0),network);
}
// Admit ordinary work only if a whole turn fits. A device interrupt may
// wake us early. Never extend the first deadline across such a wake.
static UINT64 deferred_until,tcp_due;
static int defer_turn(UINT64 now){
    if(!timers.head||!turn_budget||timers.woke||rx_held||session_ended)return 0;
    UINT64 due=timers.head->due,left=due-now;
    if(!left||left>turn_budget)return 0;
    if(deferred_until&&tick_before(deferred_until,due))return 0;
    if(remaining(now,left,lease_due)<left||remaining(now,left,tcp_due)<left||
       device_delay(now,left,1)<left)return 0;
    deferred_until=due;
    // One active wait, interruptible by any device. No PCIe register access here.
    engine_idle(now,left,0);
    return 1;
}
// -1 retries the executor, 1 resumes a timer owner and 2 services only
// the transport until the power task releases ownership.
int lab_service(int resume){
    // Only the owner that can defer a packet may yield a frame early.
    draw_budget=resume?turn_budget:0;
    int wake=engine_turn(resume);
    draw_budget=0;
    if(wake<0)return -1;
    // Keep the transport running but fence new SSH work while devices close.
    if(power_active)return 2;
    deferred_until=tcp_due=0;
    if(!wake||!resume)return 0;
    timers.woke=0;
    return 1;
}
void lab_wait(uint64_t tcp_us){
    // A full TX ring requests a completion interrupt. Keep genuine TCP deadlines.
    if(!tcp_us&&!tx_blocked)return;
    UINT64 now=ticks(),tcp=tcp_us?now+ticks_us(tcp_us<1000000?tcp_us:1000000):0;
    tcp_due=tcp;
    UINT64 delay=engine_delay(now,tcp,lease_due);
    engine_idle(now,delay,1);
}
uint32_t lab_irqs(uint64_t *v){
    v[0]=clock_ready?(tsc_mode?2:1):0;v[1]=hz;
    v[15]=clock_irqs;
    for(unsigned k=1;k<cpu_topology.count;k++)
        v[15+k]=worker_online(k)?speed_pages[k-1][AP_TIMER_COUNT/4]:0;
    v[2]=ether_irqs;v[3]=other_irqs;v[4]=msi_live;
    v[5]=idle_waits;v[6]=idle_ticks/(hz/1000);v[7]=probe_waits;v[8]=usb_irqs;
    v[9]=clock_ready&&interrupts_enabled();v[10]=foreground_irqs;
    v[11]=timers.fired;v[12]=timers.last_late;v[13]=timers.worst_late;v[14]=worker_irqs;
    // Resolve only for a report. No addresses or timer references cross the ABI.
    if(!worst_callback)return 0;
    if(worst_callback==sample_load)return 1;
    if(worst_callback==sample_status)return 2;
    if(worst_callback==io_test_alarm)return 3;
    return 4;
}

#include "reactor.h"

// Benchmarks do not hold any storage or device locks. Service the
// desktop too, outside timed work. Limit redraw checks to once per ms.
static void benchmark_turn(void){
    if(executing){task_yield(NULL);return;}
    static UINT64 next;
    UINT64 now=ticks();
    if(next&&tick_before(now,next)){
        if(timers.head)timer_dispatch(now);
        return;
    }
    next=now+ticks_ms(1);
    Engine e={now,0};
    engine_progress(&e,NULL,usb_more);
    engine_dispatch();
}
