// A queue has one foreground owner. Hardware programming is CPU local.
#ifndef NATIVE_QUEUE_H
#define NATIVE_QUEUE_H
#include <stddef.h>
#include "units.h"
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
};
struct TimerQueue {
    NativeTimer *head,*ready,*tail;
    uint64_t fired,last_late,worst_late;
    unsigned dispatching,woke;
};
// A timer stays owned across the ready snapshot. Its callback runs detached
// so that rearming cannot corrupt the batch or another core's queue.
static inline void timer_unlink(TimerQueue *q,NativeTimer *t){
    if(t->prev)t->prev->next=t->next;
    else if(q->head==t)q->head=t->next;
    else q->ready=t->next;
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
    if(!t||left==INT64_MIN)return 0;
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
    *at=t;
    if(prev?first:left>0)return TIMER_CHANGED;
    return 1;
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
    q->head=tail->next;tail->next=NULL;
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
        if(!fire){q->woke=1;result=TIMER_WOKE;continue;}
        uint64_t late=stamp()-t->due;
        q->fired++;q->last_late=late;
        if(late>q->worst_late){
            q->worst_late=late;
            // The timer itself can be temporary or rearmed with another callback.
            if(worst)*worst=fire;
        }
        fire(t,late);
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
