// One producer and one foreground owner per independent hardware queue.
// The owner alone runs the driver, including the watchdog and final callback.
// Device interrupts only update a counter. Data stays pinned through retirement.
#ifndef NATIVE_OWNER_H
#define NATIVE_OWNER_H
#include "engine.h"
#include "timers/queue.h"
#include "cpu/page.h"

enum { OWNER_SUBMIT=1, OWNER_INTERRUPT=2, OWNER_ALARM=4 };
typedef int (*OwnerStep)(void *context,unsigned events,Engine *turn);
typedef void (*OwnerFinish)(void *context,int status);
typedef struct QueueOwner {
    struct QueueOwner *next;
    OwnerStep step;
    OwnerFinish finish;
    void (*late_irq)(void *context,uint64_t now);
    void *context;
    TimerQueue *clock;
    volatile uint32_t *page;
    NativeTimer alarm;
    uint32_t request,ticket,done,review;
    int active,result;
} QueueOwner;

static inline uint32_t owner_word(const volatile uint32_t *p){
    return __atomic_load_n(p,__ATOMIC_ACQUIRE);
}
static inline void owner_publish(volatile uint32_t *p,uint32_t value){
    __atomic_store_n(p,value,__ATOMIC_RELEASE);
}
static void owner_alarm(NativeTimer *timer,uint64_t late);
static inline void owner_advance(QueueOwner *p,unsigned events,uint64_t now){
    Engine turn={now,INT64_MAX};
    int result=p->step(p->context,events,&turn);
    if(result==IO_PENDING){
        // IRQs can be coalesced or lost. Keep the driver's absolute
        // timeout represented even if the owner has no compute job.
        uint64_t due=now+turn.delay;
        // Partial completions often leave the same watchdog armed.
        if(p->alarm.queue&&p->alarm.due==due&&turn.delay)return;
        p->alarm.fire=owner_alarm;
        queue_set(p->clock,now,due,&p->alarm);
        return;
    }
    if(!(events&OWNER_ALARM))queue_cancel(p->clock,&p->alarm);
    p->active=0;
    p->result=result;
    if(p->finish)p->finish(p->context,result);
    // Per-queue DONE carries the result. The per-core counter is only a
    // notification for speed.S and may cover several independent replies.
    owner_publish(&p->done,p->ticket);
    ++p->page[AP_QUEUE_DONE/4];
}
static void owner_alarm(NativeTimer *timer,uint64_t late){
    QueueOwner *p=(QueueOwner *)((uint8_t *)timer - offsetof(QueueOwner,alarm));
    owner_advance(p,OWNER_ALARM,timer->due+late);
}
// One boot-time producer may prepend fully initialized, permanent owners.
// Each queue has its own sequence and watchdog. Only notification counters
// are shared. No ring walk or time read on a compute-only turn.
static inline int owner_bind(QueueOwner *p,volatile uint32_t *page){
    if(!page||!p->step||p->page)return 0;
    QueueOwner **head=(QueueOwner **)(page+AP_QUEUE_PTR/4);
    p->page=page;
    p->next=__atomic_load_n(head,__ATOMIC_RELAXED);
    __atomic_store_n(head,p,__ATOMIC_RELEASE);
    return 1;
}
static inline int owner_busy(const QueueOwner *p){
    return owner_word(&p->request)!=owner_word(&p->done)||owner_word(&p->review);
}
static inline uint32_t owner_irqs(const QueueOwner *p){
    return owner_word(p->page+AP_QUEUE_IRQ/4);
}
static inline int owner_turn(uint8_t *page,TimerQueue *clock,uint64_t (*stamp)(void)){
    uint32_t *words=(uint32_t *)page;
    uint32_t req=owner_word(words+AP_QUEUE_REQ/4);
    uint32_t irq=owner_word(words+AP_QUEUE_IRQ/4);
    int notified=irq!=words[AP_QUEUE_SEEN/4];
    if(!notified&&req==words[AP_QUEUE_ACK/4])return 0;
    words[AP_QUEUE_SEEN/4]=irq;
    QueueOwner *p=__atomic_load_n((QueueOwner **)(page+AP_QUEUE_PTR),__ATOMIC_ACQUIRE);
    for(;p;p=p->next){
        unsigned events=notified?OWNER_INTERRUPT:0;
        uint32_t ticket=owner_word(&p->request);
        if(!p->active&&ticket!=p->ticket){
            p->clock=clock;
            p->ticket=ticket;p->active=1;
            events|=OWNER_SUBMIT;
        }
        if(p->active&&events)owner_advance(p,events,stamp());
        else if(!p->active&&p->late_irq){
            unsigned review=owner_word(&p->review);
            if(notified||review)p->late_irq(p->context,stamp());
            if(review){
                owner_publish(&p->review,0);
                ++words[AP_QUEUE_DONE/4];
            }
        }
    }
    // A concurrent post advanced REQ. Acknowledge just the observed value.
    owner_publish(words+AP_QUEUE_ACK/4,req);
    return 1;
}
#endif
