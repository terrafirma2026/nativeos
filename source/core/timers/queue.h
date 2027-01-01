// A queue has one foreground owner. Hardware programming is CPU local.
#ifndef NATIVE_QUEUE_H
#define NATIVE_QUEUE_H
#include <stddef.h>
#include "units.h"
enum { TIMER_BATCH=8, TIMER_CHANGED=2 };
enum { TIMER_RAN=1, TIMER_WOKE=2 };
typedef struct NativeTimer NativeTimer;
typedef void (*TimerCallback)(NativeTimer *self,uint64_t late_ticks);
struct NativeTimer {
    uint64_t due;
    NativeTimer *next;
    TimerCallback fire;
};
typedef struct {
    NativeTimer *head,*ready;
    uint64_t fired,last_late,worst_late;
    unsigned dispatching,woke;
} TimerQueue;
static inline int timer_unlink(NativeTimer **p,NativeTimer *t){
    while(*p&&*p!=t)p=&(*p)->next;
    if(!*p)return 0;
    *p=t->next;t->next=NULL;
    return 1;
}
static inline int queue_cancel(TimerQueue *q,NativeTimer *t){
    if(!t)return 0;
    int first=q->head==t;
    int removed=timer_unlink(&q->head,t)||timer_unlink(&q->ready,t);
    return first?TIMER_CHANGED:removed;
}
// Compare against the same now even when one deadline is already late.
// Equal deadlines retain submission order. Tick zero is a valid timestamp.
static inline int queue_set(TimerQueue *q,uint64_t now,uint64_t due,NativeTimer *t){
    if(!t)return 0;
    int64_t left=(int64_t)(due-now);
    if(left==INT64_MIN)return 0;
    int first=q->head==t;
    // Find the insertion link while looking for the old occurrence.
    // If the timer moves earlier, only its unvisited suffix needs a search.
    NativeTimer **p=&q->head;
    while(*p&&*p!=t&&(int64_t)((*p)->due-now)<=left)p=&(*p)->next;
    if(*p==t){
        *p=t->next;
        while(*p&&(int64_t)((*p)->due-now)<=left)p=&(*p)->next;
    }else if(!timer_unlink(p,t)&&q->ready)timer_unlink(&q->ready,t);
    t->due=due;t->next=*p;*p=t;
    if(q->head==t?left>0:first)return TIMER_CHANGED;
    return 1;
}
// Keep a snapshot of this batch. Callbacks may cancel other ready timers,
// rearm themselves or enqueue immediate work for the next engine pass.
// The initial probe can use a relaxed TSC read. An older observation
// only defers work. Measure lateness at the actual call with ordered_time.
static inline int queue_take(TimerQueue *q,uint64_t now){
    if(!q->head||tick_before(now,q->head->due)||q->dispatching)return 0;
    q->dispatching=1;
    q->ready=q->head;
    NativeTimer *tail=q->head;
    for(unsigned i=1;i<TIMER_BATCH&&tail->next&&!tick_before(now,tail->next->due);i++)
        tail=tail->next;
    q->head=tail->next;tail->next=NULL;
    return 1;
}
static inline int queue_run_tracked(TimerQueue *q,uint64_t (*stamp)(void),TimerCallback *worst){
    int result=TIMER_RAN;
    while(q->ready){
        NativeTimer *t=q->ready;
        q->ready=t->next;t->next=NULL;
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
