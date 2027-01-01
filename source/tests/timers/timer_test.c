// Exercise the production queue with a deterministic clock and no MMIO.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t UINT32;
typedef uint64_t UINT64,UINTN;
typedef int64_t INT64;
#include "core/timers/tsc.h"
static uint64_t now,armed;
static unsigned reads;
static uint64_t ordered_time(void){reads++;return now;}
#include "core/timers/timer.h"
static void timer_rearm(void){armed=timers.head?timers.head->due:0;}
static NativeTimer a,b,c;
static unsigned runs,order[8];
static uint64_t last;
static void record(NativeTimer *t,uint64_t late){
    assert(runs<8&&!tick_before(now,t->due));
    assert(late==now-t->due);
    order[runs++]=t==&a?1:t==&b?2:3;
    last=late;
}
static void change(NativeTimer *self,uint64_t late){
    record(self,late);
    assert(timer_cancel(&b));
    assert(timer_after_ns(0,self));
    timer_dispatch(now); // no recursion or immediate self-rearm loop
    self->fire=record;
}
static void clock_conversion(void){
    const uint64_t divisor[]={1,2,999,1000,792003,1000000,20000000,24000000,UINT32_MAX};
    uint64_t x=1;
    for(unsigned i=0;i<sizeof divisor/sizeof *divisor;i++){
        uint64_t d=divisor[i];
        ClockScale s=clock_scale(d);
        assert(clock_units(s,0)==0&&clock_units(s,UINT64_MAX)==UINT64_MAX/d);
        for(unsigned j=0;j<10000;j++){
            x=x*6364136223846793005ULL+1;
            uint64_t boundary=x-x%d;
            assert(clock_units(s,x)==x/d&&clock_units(s,boundary)==boundary/d);
            assert(clock_units(s,boundary-1)==(boundary-1)/d);
        }
    }
    puts("PASS exact clock scaling at integral boundaries and across the full counter range");
}
static void conversion(void){
    assert(tsc_rate(2,225,24000000)==2700000000ULL);
    assert(tsc_rate(3,2,25000000)==16666667);
    assert(!tsc_rate(1,100,0)&&!tsc_rate(0,1,24000000)&&!tsc_rate(1,0,24000000));
    assert(!tsc_rate(1,UINT32_MAX,UINT32_MAX)&&!tsc_rate(10,1,1));
    puts("PASS TSC clock ratio, rounding, missing crystal and invalid firmware rates");
    hz=792129400;
    assert(ticks_ns(0)==0&&ticks_ns(1)==1&&ticks_ns(10)==8);
    assert(ticks_us(1)==793&&ticks_ms(1)==792130&&ticks_seconds(1)==hz);
    assert(ticks_ns(1000000000)==hz&&ticks_us(1000000)==hz);
    assert(ticks_seconds(UINT64_MAX)==UINT64_MAX);
    assert(ticks_ns(UINT64_MAX)==UINT64_MAX);
    hz=TSC_MAX_HZ;
    assert(ticks_ns(1)==20&&ticks_ns(1000000000)==TSC_MAX_HZ);
    assert(ticks_seconds(INT64_MAX/hz)==(INT64_MAX/hz)*hz);
    assert(ticks_seconds(INT64_MAX/hz+1)==UINT64_MAX);
    assert(apic_count(0,hz,1000000000)==0&&apic_count(1,hz,1000000000)==1);
    assert(apic_count(21,hz,1000000000)==2);
    assert(apic_count(hz*4,hz,1000000000)==4000000000u);
    assert(apic_count(hz*5,hz,1000000000)==UINT32_MAX);
    hz=792129400;
    puts("PASS nanosecond ceiling, long intervals, overflow and APIC saturation");
}
static void reposition(void){
    TimerQueue q={0};
    NativeTimer x={0},y={0},z={0};
    assert(queue_set(&q,1,5,&x)==TIMER_CHANGED);
    assert(queue_set(&q,1,7,&y)==1&&queue_set(&q,1,9,&z)==1);
    assert(queue_set(&q,1,5,&z)==1&&x.next==&z&&z.next==&y);
    assert(queue_set(&q,1,7,&x)==TIMER_CHANGED&&q.head==&z&&y.next==&x);
    TimerQueue other={0};
    assert(q.tail==&x&&!queue_cancel(&other,&x)&&!queue_set(&other,1,8,&x));
    assert(queue_take(&q,7)&&q.ready==&z&&!q.tail);
    assert(queue_set(&q,7,9,&y)==TIMER_CHANGED&&q.ready==&z&&z.next==&x);
    assert(queue_set(&q,7,9,&x)==1&&!z.next&&q.head==&y&&y.next==&x&&!x.next);
    assert(queue_cancel(&q,&x)==1&&q.tail==&y&&!y.next);
    assert(queue_cancel(&q,&z)==1&&!q.ready&&q.head==&y);
    queue_run(&q,ordered_time);
    assert(queue_cancel(&q,&y)==TIMER_CHANGED&&!q.head&&!q.tail);
    assert(queue_set(&other,7,9,&x)==TIMER_CHANGED&&queue_cancel(&other,&x));
}
static unsigned in_irq,in_turn;
static void count_call(NativeTimer *t,uint64_t late){
    assert(t->due+late==now);
    if(t->delivered)in_irq++;
    else in_turn++;
}
static NativeTimer *interrupt_at(TimerQueue *q,uint64_t stamp){
    now=stamp;
    return queue_irq(q,&stamp,ordered_time);
}
static void advance(NativeTimer *t,uint64_t late){
    assert(t->delivered&&t->due+late==now);
    now+=3;
}
static void close_deadlines(void){
    TimerQueue q={0};
    NativeTimer first={.mode=TIMER_DIRECT,.fire=advance};
    NativeTimer second=first,later=first;
    uint64_t stamp=now=UINT64_MAX-1;
    assert(queue_set(&q,now,now,&first)&&queue_set(&q,now,0,&second)&&queue_set(&q,now,8,&later));
    reads=0;
    assert(queue_irq(&q,&stamp,ordered_time)==&later);
    assert(first.delivered&&second.delivered&&!later.delivered);
    assert(second.irq_late==1&&reads==2&&stamp==4);
    assert(queue_take(&q,now));
    queue_run(&q,ordered_time);
    assert(now==4&&q.fired==2&&q.direct==1);
    assert(interrupt_at(&q,8)==NULL&&later.delivered&&now==11);
    puts("PASS adjacent deadlines across wrap, no early callback, wait or replay");
}
static void direct_delivery(void){
    close_deadlines();
    TimerQueue q={0};
    NativeTimer d={.mode=TIMER_DIRECT,.fire=count_call},a={.fire=count_call};
    NativeTimer b={.mode=TIMER_DIRECT,.fire=count_call},invalid={.mode=TIMER_DIRECT};
    assert(!queue_set(&q,1,2,&invalid));
    assert(queue_set(&q,1,20,&a)&&queue_set(&q,1,20,&d)&&queue_set(&q,1,25,&b));
    assert(q.direct==2&&interrupt_at(&q,19)==&a&&!in_irq);
    now=21;
    assert(interrupt_at(&q,now)==&b&&in_irq==1&&!in_turn&&d.irq_late==1);
    assert(interrupt_at(&q,now)==&b&&in_irq==1&&queue_take(&q,now));
    // A later timer may interrupt while the previous batch is detached.
    now=25;
    assert(!interrupt_at(&q,now)&&in_irq==2);
    queue_run(&q,ordered_time);
    assert(in_turn==1&&q.direct==1&&q.last_late==1);
    assert(queue_take(&q,now));
    queue_run(&q,ordered_time);
    assert(q.fired==3&&in_irq==2&&!q.direct);
    assert(queue_set(&q,now,now,&d)&&!d.delivered);
    assert(queue_take(&q,now)&&!interrupt_at(&q,now));
    queue_run(&q,ordered_time);
    assert(in_turn==2&&!q.direct);
    assert(queue_set(&q,now,now+1,&b)&&queue_cancel(&q,&b)&&!q.direct);
    assert(!interrupt_at(&q,now+2)&&in_irq==2);
    NativeTimer burst[TIMER_BATCH+1]={0};
    now=UINT64_MAX-1;
    for(unsigned i=0;i<=TIMER_BATCH;i++){
        burst[i]=(NativeTimer){.mode=TIMER_DIRECT,.fire=count_call};
        assert(queue_set(&q,now,0,burst+i));
    }
    assert(interrupt_at(&q,now)==burst);
    now=0;
    interrupt_at(&q,now);interrupt_at(&q,now);
    assert(in_irq==2+TIMER_BATCH&&queue_take(&q,now));
    queue_run(&q,ordered_time);
    interrupt_at(&q,now);
    assert(in_irq==3+TIMER_BATCH&&queue_take(&q,now));
    queue_run(&q,ordered_time);
    assert(!q.direct&&!q.head&&!q.ready);
    command_wake.mode=TIMER_DIRECT;
    command_wake.fire=count_call;
    assert(timer_set(0,10,&command_wake));
    now=10;
    interrupt_at(&timers,now);
    assert(command_wake.delivered&&command_wake.queue);
    timers.woke=0; // idle may consume any earlier wake before retirement
    assert(timer_dispatch(now)==TIMER_WOKE&&timers.woke&&!command_wake.queue);
    // Keeping the retired command around must not wake on a peer's expiry.
    timers.woke=0;
    assert(timer_set(10,11,&a));
    now=11;
    assert(timer_dispatch(now)==TIMER_RAN&&!timers.woke);
    command_wake=(NativeTimer){.wake=1};timers=(TimerQueue){0};
    puts("PASS mixed direct and deferred delivery, overlapping batches, cancellation, replay, burst and wrap");
}
int main(void){
    direct_delivery();
    reads=0;
    clock_conversion();
    conversion();
    reposition();
    TimerQueue cpu[4]={0};
    NativeTimer burst[4][TIMER_BATCH+2]={0};
    for(unsigned i=0;i<4;i++)
        for(unsigned k=0;k<TIMER_BATCH+2;k++)
            assert(queue_set(&cpu[i],1,50+i,&burst[i][k]));
    for(unsigned i=0;i<4;i++){
        assert(!queue_take(&cpu[i],49+i));
        assert(queue_take(&cpu[i],50+i));
        assert(cpu[i].ready==burst[i]&&cpu[i].head==&burst[i][TIMER_BATCH]);
        assert(!queue_take(&cpu[i],50+i)&&queue_delay(&cpu[i],50+i,100)==0);
        queue_run(&cpu[i],ordered_time);
        assert(queue_take(&cpu[i],50+i));
        queue_run(&cpu[i],ordered_time);
        assert(!cpu[i].head&&!cpu[i].ready&&cpu[i].woke);
    }
    puts("PASS four isolated queues, bounded burst and immediate continuation");
    now=100;
    a.fire=b.fire=c.fire=record;
    assert(timer_after_ns(10,&a)&&armed==108&&reads==1);
    assert(timer_after_us(1,&b)&&armed==108&&reads==2);
    assert(timer_after_ms(1,&c)&&armed==108&&reads==3);
    assert(!timer_after_seconds(UINT64_MAX,&a)&&armed==108);
    assert(!timer_after_ticks(UINT64_MAX,&a)&&armed==108);
    assert(timer_at_ticks(103,&c)&&armed==103);
    assert(timer_cancel(&c)&&!timer_cancel(&c)&&armed==108);
    now=107;timer_dispatch(now);
    assert(!runs&&timer_delay(now,100)==1);
    now=108;timer_dispatch(now);
    assert(runs==1&&!last&&armed==893&&!worst_callback);
    now=900;timer_dispatch(now);
    assert(runs==2&&last==7&&!timers.head&&timers.worst_late==7);
    assert(timer_at_ticks(888,&a)&&runs==2);
    assert(!timer_delay(now,100));timer_dispatch(now);
    assert(runs==3&&last==12&&timers.fired==3&&worst_callback==record);
    puts("PASS earlier rearm, no early fire, cancellation, exact and overdue dispatch");
    now=950;runs=0;a.fire=change;
    timer_at_ticks(950,&a);timer_at_ticks(950,&b);timer_at_ticks(950,&c);
    now=963;unsigned before=reads;
    timer_dispatch(now);
    assert(runs==2&&order[0]==1&&order[1]==3&&timers.head==&a);
    // The first of two equally late callbacks retains the record even if
    // it replaces its own handler before the next dispatch. One rearm read.
    assert(reads==before+3&&timers.worst_late==13&&worst_callback==change&&a.fire==record);
    timer_dispatch(now);assert(runs==3&&order[2]==1&&!timers.head);
    assert(!timers.last_late&&worst_callback==change);
    puts("PASS stable ties, ready cancellation, nonrecursive zero-delay rearm");
    puts("PASS worst timer retains callback across ties and rearm without extra TSC reads");
    now=UINT64_MAX-2;runs=0;
    assert(timer_after_ticks(3,&a)&&a.due==0);
    turn_budget=2;
    assert(!timer_near(now+1)&&timer_near(0));
    draw_budget=turn_budget;
    assert(!timer_near(now)&&timer_near(now+1)&&timer_near(0)&&timer_near(1));
    assert(!timer_dispatch(now+1)&&armed==0&&timers.head==&a);
    draw_budget=turn_budget=0;
    assert(timer_after_ticks(4,&b)&&timer_after_ticks(2,&c));
    assert(timer_delay(now,9)==2);
    now=UINT64_MAX;timer_dispatch(now);
    assert(runs==1&&order[0]==3&&timer_delay(now,9)==1);
    now=0;timer_dispatch(now);assert(runs==2&&order[1]==1);
    now=1;timer_dispatch(now);assert(runs==3&&order[2]==2);
    assert(wake_in_seconds(1)&&armed==1+hz);
    assert(wake_in_ms(1)&&armed==792131);
    assert(wake_in_us(1)&&armed==794);
    assert(wake_in_ns(10)&&armed==9);
    assert(wake_in_ticks(2)&&armed==3);
    assert(timer_at_ticks(4,&command_wake)&&wake_cancel()&&armed==4);
    assert(wake_at_ticks(8)&&timer_cancel(&command_wake)&&armed==8);
    now=7;timer_dispatch(now);assert(!timers.woke&&armed==8);
    now=42;assert(timer_dispatch(now)==TIMER_WOKE&&timers.woke&&!timers.head);
    // RX can bypass idle. An uncleared wake latch must not suppress
    // the next turn when only a regular callback fired.
    assert(timer_at_ticks(now,&a)&&timer_dispatch(now)==TIMER_RAN);
    assert(timers.woke&&!timer_dispatch(now));
    assert(worst_callback==change&&timers.worst_late==13);
    puts("PASS tick-zero rollover, wake-only replacement and independent SSH timer");
}
