// Count hardware accesses on the production path without privileged opcodes.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t UINT32;
typedef uint64_t UINT64,UINTN;
typedef int64_t INT64;
#include "core/timers/tsc.h"
static uint64_t now,clock_irqs,target;
static uint32_t lapic_hz=100000000;
static unsigned reads,writes,step,calls;
static int clock_ready=1,tsc_mode=1;
static uint64_t ordered_time(void){reads++;now+=step;return now;}
static void (*on_write)(void);
static void clock_deadline(uint64_t when){
    assert(tsc_mode);writes++;target=when;
    if(on_write)on_write();
}
static void apic_write(unsigned reg,uint32_t count){
    assert(!tsc_mode&&reg==0x380);writes++;target=count;
}
#include "core/timers/timer.h"
#define ticks() ordered_time()
#include "core/timers/alarm.h"
#undef ticks
static void interrupt_write(void){
    on_write=NULL;
    clock_irqs++;
    clock_until(now,now+200);
}
static void callback(NativeTimer *self,uint64_t late){
    assert(now-self->due==late);calls++;
}
int main(void){
    NativeTimer bg={0},short_wait={.fire=callback},later={0};
    hz=792129400;now=100;
    assert(timer_at_ticks(5000,&bg)&&target==5000&&writes==1);
    uint64_t when=6000;
    reads=0;
    assert(clock_prepare_wait(&when)&&when==5000&&!reads&&writes==1);
    when=100;
    assert(!clock_prepare_wait(&when)&&reads==1&&writes==1);
    puts("PASS cached wait skips the probe and expired wait returns without reprogramming");
    reads=0;
    assert(timer_after_ticks(6000,&later)&&reads==1&&writes==1);
    timer_rearm();timer_rearm();
    assert(reads==1&&writes==1);
    assert(timer_cancel(&later)&&writes==1);
    // Eight ticks elapse before the alarm could be written. The old future
    // deadline stays programmed throughout this request and its callback.
    step=12;
    assert(timer_after_ns(10,&short_wait)&&writes==1);
    timer_dispatch(now);
    assert(calls==1&&target==5000&&writes==1);
    step=0;reads=0;
    assert(timer_after_ticks(0,&short_wait)&&reads==1);
    timer_dispatch(now);
    assert(calls==2&&writes==1);
    puts("PASS expired 10 ns and immediate callback with zero timer register writes");
    assert(timer_at_ticks(500,&short_wait)&&writes==2&&target==500);
    assert(timer_at_ticks(500,&short_wait)&&writes==2);
    assert(timer_cancel(&short_wait)&&writes==3&&target==5000);
    assert(timer_cancel(&bg)&&writes==4&&!target);
    timer_rearm();assert(writes==4);
    now=UINT64_MAX-4;
    when=2;
    assert(clock_prepare_wait(&when)&&when==UINT64_MAX&&target==UINT64_MAX);
    assert(timer_at_ticks(0,&bg)&&target==UINT64_MAX);
    now=0;clock_irqs++;target=0; // hardware clears the expired deadline
    unsigned expired=writes;
    timer_dispatch(now);
    assert(timers.woke&&!timers.head&&!target&&writes==expired);
    assert(timer_at_ticks(100,&bg)&&target==100);
    clock_irqs++; // unrelated late IRQ while the target is still future
    assert(timer_cancel(&bg)&&!target&&writes==expired+2);
    puts("PASS unchanged wake reuses alarm, cancellation restores it and zero wraps");
    tsc_mode=0;writes=0;
    assert(timer_after_seconds(60,&bg)&&target==UINT32_MAX&&writes==1);
    timer_rearm();assert(writes==1);
    now=hz*43;clock_irqs++;timer_rearm();
    assert(target==17*lapic_hz&&writes==2);
    now++;clock_irqs++;reads=0;
    when=timers.head->due;
    assert(clock_prepare_wait(&when)&&reads==1&&writes==3);
    assert(timer_cancel(&bg)&&!target);
    puts("PASS APIC saturation and early timer IRQ invalidate cached expiry");
    tsc_mode=1;on_write=interrupt_write;
    when=now+100;
    assert(clock_prepare_wait(&when)&&target==now+200);
    assert(!clock_armed(when)&&!clock_armed(target));
    assert(clock_prepare_wait(&when)&&target==when&&clock_armed(when));
    puts("PASS interrupt during alarm write cannot publish a stale cache hit");
}
