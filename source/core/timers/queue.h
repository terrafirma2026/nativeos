// A queue has one foreground owner. Hardware programming is CPU local.
#ifndef NATIVE_QUEUE_H
#define NATIVE_QUEUE_H
#include <stddef.h>
#include "units.h"
// Direct callbacks run with interrupts masked and must use integer registers
// only. They may signal their owner but never edit a queue or call a driver.
#if defined(__x86_64__) || defined(__i386__)
#define TIMER_IRQ_FN __attribute__((target("general-regs-only")))
#else
#define TIMER_IRQ_FN
#endif
enum { TIMER_DEFERRED, TIMER_DIRECT };
enum { TIMER_BATCH=8, TIMER_CHANGED=2 };
enum { TIMER_RAN=1, TIMER_WOKE=2 };
typedef struct NativeTimer NativeTimer;
typedef struct TimerQueue TimerQueue;
typedef void (*TimerCallback)(NativeTimer *self,uint64_t late_ticks);
struct NativeTimer {
    uint64_t due;
    NativeTimer *next;
    TimerCallback fire;
    NativeTimer *prev;
    TimerQueue *queue;
    uint8_t mode,wake;
    volatile uint8_t delivered;
    uint64_t irq_late;
};
struct TimerQueue {
    NativeTimer *head,*ready,*tail;
    uint64_t fired,last_late,worst_late;
    unsigned direct;
    uint8_t dispatching,woke;
};
// Same CPU, one writer. The interrupt reads only the forward links. Publish
// a fully initialised node with one aligned store, and unlink it before reuse.
// This keeps the sorted insertion walk interruptible even on a long queue.
static inline void queue_publish(NativeTimer **at,NativeTimer *t){
    __atomic_store_n(at,t,__ATOMIC_RELEASE);
    __asm__ volatile("":::"memory");
}
// A timer stays owned across the ready snapshot. Only the foreground
// detaches it, including after a direct callback ran in the IRQ.
static inline void timer_unlink(TimerQueue *q,NativeTimer *t){
    if(t->prev)queue_publish(&t->prev->next,t->next);
    else if(q->head==t)queue_publish(&q->head,t->next);
    else q->ready=t->next;
    if(t->mode==TIMER_DIRECT)q->direct--;
    if(t->next)t->next->prev=t->prev;
    else if(q->tail==t)q->tail=t->prev;
}
static inline int queue_cancel(TimerQueue *q,NativeTimer *t){
    if(!t||t->queue!=q)return 0;
    int first=q->head==t;
    timer_unlink(q,t);
    t->queue=NULL;
    t->next=t->prev=NULL;
    return first?TIMER_CHANGED:1;
}
// Compare against one sample even when a deadline is overdue. Appending
// monotonically increasing or equal deadlines takes constant time.
static inline int queue_set(TimerQueue *q,uint64_t now,uint64_t due,NativeTimer *t){
    int64_t left=(int64_t)(due-now);
    if(!t||left==INT64_MIN||t->mode>TIMER_DIRECT||
       (t->mode==TIMER_DIRECT&&!t->fire))return 0;
    int first=q->head==t;
    if(t->queue){
        if(t->queue!=q)return 0;
        timer_unlink(q,t);
    }
    NativeTimer *prev=q->tail;
    if(prev&&(int64_t)(prev->due-now)>left){
        prev=NULL;
        for(NativeTimer *p=q->head;p&&(int64_t)(p->due-now)<=left;p=p->next)prev=p;
    }
    NativeTimer **at=prev?&prev->next:&q->head;
    t->due=due;t->prev=prev;t->next=*at;t->queue=q;
    if(*at)(*at)->prev=t;
    else q->tail=t;
    t->delivered=0;
    if(t->mode==TIMER_DIRECT)q->direct++;
    queue_publish(at,t);
    if(prev?first:left>0)return TIMER_CHANGED;
    return 1;
}
// Never detach a node under the interrupted foreground. A completion
// remains visible until that owner reaps it. A repeated IRQ cannot fire it
// twice. Reuse the alarm's clock read to catch deadlines that passed
// during this batch. Never wait for a future deadline inside an IRQ.
static inline TIMER_IRQ_FN NativeTimer *queue_irq(TimerQueue *q,uint64_t *stamp,uint64_t (*read_clock)(void)){
    uint64_t now=*stamp;
    NativeTimer *t=q->head;
    for(unsigned i=0;t&&i<TIMER_BATCH;i++,t=t->next){
        if((int64_t)(now-t->due)<0){
            now=read_clock();
            if((int64_t)(now-t->due)<0){*stamp=now;return t;}
        }
        if(t->mode!=TIMER_DIRECT||t->delivered)continue;
        t->irq_late=now-t->due;
        t->delivered=1;
        t->fire(t,t->irq_late);
    }
    return NULL;
}
// Keep a snapshot of this batch. Callbacks may cancel other ready timers,
// rearm themselves or enqueue immediate work for the next engine pass.
// The initial probe can use a relaxed TSC read. An older observation
// only defers work. Measure lateness at the actual call with ordered_time.
static inline int queue_due(const TimerQueue *q,uint64_t now){
    return q->head&&!tick_before(now,q->head->due)&&!q->dispatching;
}
static inline void queue_batch(TimerQueue *q,uint64_t now){
    q->dispatching=1;
    q->ready=q->head;
    NativeTimer *tail=q->head;
    for(unsigned i=1;i<TIMER_BATCH&&tail->next&&!tick_before(now,tail->next->due);i++)
        tail=tail->next;
    queue_publish(&q->head,tail->next);
    tail->next=NULL;
    if(q->head)q->head->prev=NULL;
    else q->tail=NULL;
}
static inline int queue_take(TimerQueue *q,uint64_t now){
    if(!queue_due(q,now))return 0;
    queue_batch(q,now);
    return 1;
}
static inline int queue_run_tracked(TimerQueue *q,uint64_t (*stamp)(void),TimerCallback *worst){
    int result=TIMER_RAN;
    while(q->ready){
        NativeTimer *t=q->ready;
        q->ready=t->next;
        if(q->ready)q->ready->prev=NULL;
        t->next=NULL;t->queue=NULL;
        TimerCallback fire=t->fire;
        if(t->mode==TIMER_DIRECT)q->direct--;
        // Signal the owner exactly once on retirement. An earlier IRQ
        // can finish before the owner is free to submit its next request.
        if(!fire||t->wake){q->woke=1;result=TIMER_WOKE;}
        if(!fire)continue;
        // Already overdue on submission, or the foreground won the race
        // with the interrupt. Claim locally rather than arm another alarm.
        unsigned delivered=t->delivered;
        uint64_t late=delivered?t->irq_late:stamp()-t->due;
        q->fired++;q->last_late=late;
        if(late>q->worst_late){
            q->worst_late=late;
            // The timer itself can be temporary or rearmed with another callback.
            if(worst)*worst=fire;
        }
        if(!delivered)fire(t,late);
#if defined(NATIVE_TRACE) && defined(NATIVE_BSP_QUEUE)
        if(capture.active)store_gap(&capture.path[delivered?TR_DIRECT:TR_DEFERRED],late);
#endif
    }
    q->dispatching=0;
    return result;
}
static inline void queue_run(TimerQueue *q,uint64_t (*stamp)(void)){
    queue_run_tracked(q,stamp,NULL);
}
static inline uint64_t queue_delay(const TimerQueue *q,uint64_t now,uint64_t cap){
    if(!q->head)return cap;
    uint64_t left=q->head->due-now;
    if((int64_t)left<=0)return 0;
    return left<cap?left:cap;
}
#endif
