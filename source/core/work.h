// Driver-owned records. An owner is the resource with exclusive completion
// rights (for instance a controller ring), not the calling application.
// Zero-initialize before first use. A non-null owner means submitted.
#include "interrupts/wake.h"
typedef struct IoWork {
    struct IoWork *next,*link;
    IoStep step;
    void *ctx,*owner;
    int result;
    UINT64 due;
    struct IoWork **prev,**signal,**slot;
} IoWork;
static IoWork *io_work;
static IoWork *io_incoming,*io_sleep,**io_listener;
static IoWork *io_slots[WAKE_COUNT];
volatile uint32_t io_notices;
static UINT64 io_due;
static void *io_granted;
static int io_in_task,io_again;
// A step may sleep until its deadline or an exclusive completion. A task
// may probe before it yields, so only the parked step can arm a signal.
static inline int io_listen(IoWork **signal){
    if(!io_granted||io_in_task||(signal&&*signal))return 0;
    io_listener=signal?signal:&io_sleep;
    return 1;
}
static inline int io_live(void){return io_work||io_sleep;}
static void io_insert(IoWork *w,UINT64 due){
    IoWork **p=&io_sleep;
    while(*p&&(int64_t)((*p)->due-due)<=0)p=&(*p)->next;
    w->due=due;
    w->prev=p;
    w->next=*p;
    if(*p)(*p)->prev=&w->next;
    *p=w;
    if(io_listener!=&io_sleep){
        w->signal=io_listener;
        *io_listener=w;
    }
}
static __attribute__((noinline)) void io_ready(IoWork *w){
    if(w->signal){*w->signal=NULL;w->signal=NULL;}
    *w->prev=w->next;
    if(w->next)w->next->prev=w->prev;
    w->prev=NULL;
    IoWork **list=io_granted?&io_incoming:&io_work;
    w->next=*list;
    *list=w;
}
static inline void io_signal(IoWork **slot){
    if(*slot)io_ready(*slot);
    io_again=1;
}
// Consume only signalled lanes. A notice is a hint, never proof of a
// completion. The driver rechecks its sequence and hardware on resume.
static void io_collect(void){
    uint32_t bits=__atomic_exchange_n(&io_notices,0,__ATOMIC_RELAXED);
    for(;bits;bits&=bits-1){
        IoWork *w=io_slots[__builtin_ctz(bits)];
        if(w)io_ready(w);
    }
}

// One intrusive index spans ready, incoming, running and parked work.
// Compare full keys on collision. The back link retires the claim without
// repeating the lookup, even if a sibling left the chain first.
static IoWork *io_owners[64];
static inline IoWork **io_owner(void *owner){
    uint32_t key=(uint32_t)((uintptr_t)owner>>3)*0x9e3779b9u;
    IoWork **at=&io_owners[key>>26];
    while(*at&&(*at)->owner!=owner)at=&(*at)->link;
    return at;
}
// Test before a doorbell or destructive probe. A running task may use
// its own ring and any unclaimed resource. Only a resumable task can
// coordinate child work. A raw step remains restricted to its own ring.
static __attribute__((noinline)) int io_conflict(void *owner){
    if(pending_io&&pending_io->owner==owner)return 1;
    if(io_granted&&(!io_in_task||owner==io_granted))return owner!=io_granted;
    return *io_owner(owner)!=NULL;
}
static inline int io_busy(void *owner){
    return owner&&(io_live()||pending_io)&&io_conflict(owner);
}
static __attribute__((noinline)) int io_submit(IoWork *w,IoStep step,void *ctx,void *owner){
    if(!owner||!step||w->owner||(io_granted&&!io_in_task)||(pending_io&&pending_io->owner==owner))return 0;
    IoWork **slot=io_owner(owner);
    if(*slot)return 0;
    IoWork **queue=io_granted?&io_incoming:&io_work;
    w->next=*queue;
    w->step=step;
    w->ctx=ctx;
    w->owner=owner;
    w->result=IO_PENDING;
    w->slot=slot;
    *slot=w;
    io_again=1;
    *queue=w;
    return 1;
}
// Collect the earliest wake during dispatch. A submission or a completed
// dependency makes the list runnable until the next pass.
static inline UINT64 io_window(UINT64 now,UINT64 delay){
    if(io_again&&io_live())return 0;
    if(io_sleep){
        if(io_notices)return 0;
        delay=engine_limit(now,delay,io_sleep->due);
    }
    if(!io_work)return delay;
    return engine_limit(now,delay,io_due);
}
static void io_advance(Engine *e){
    io_again=0;
    if(io_notices)io_collect();
    while(io_sleep&&(int64_t)(io_sleep->due-e->now)<=0)io_ready(io_sleep);
    if(!io_work){
        if(io_sleep)e->delay=engine_limit(e->now,e->delay,io_sleep->due);
        return;
    }
    IoWork **at=&io_work;
    int finished=0;
    UINT64 next=INT64_MAX;
    while(*at){
        IoWork *w=*at;
        Engine turn={e->now,INT64_MAX};
        io_listener=NULL;
        io_granted=w->owner;
        int rc=w->step(w->ctx,&turn);
        io_granted=NULL;
        if(rc){
            *w->slot=w->link;
            if(w->link)w->link->slot=w->slot;
            w->owner=NULL;
            w->link=NULL;
            *at=w->next;
            w->next=NULL;
            w->result=rc;
            finished=1;
        }else if(io_listener&&turn.delay){
            *at=w->next;
            io_insert(w,e->now+turn.delay);
        }else{
            if(turn.delay<next)next=turn.delay;
            at=&w->next;
        }
    }
    // Another owner (including the parked foreground) may have checked
    // this result earlier in the pass. Recheck once before any idle wait.
    while(io_incoming){
        IoWork *p=io_incoming;
        io_incoming=p->next;
        p->next=io_work;
        io_work=p;
        io_again=1;
    }
    if(finished||io_again)next=0;
    io_due=e->now+next;
    e->delay=finished?0:io_window(e->now,e->delay);
}
