// Only control sequences that need to preserve C locals across independent
// waits use a private stack. Ordinary submissions use just an IoWork.
#include "continuation.h"
typedef struct {
    IoWork work;
    UINT64 *base,*sp;
    IoRequest *wait;
    void (*run)(void);
    unsigned pages;
} IoTask;
static IoTask *executing;
static IoTask desktop_job,remote_job;
static inline void desktop_reclaim(void);

static void task_entry(void) __attribute__((noreturn));
static void task_entry(void){
    for(;;){
        IoTask *t=executing;
        t->run();
        t->run=NULL;
        io_switch(&t->sp);
    }
}
static void task_yield(IoRequest *r){
    IoTask *t=executing;
    t->wait=r;
    LifeScope saved=life_switch((LifeScope){0});
    io_switch(&t->sp);
    life_leave(&saved);
    if(t==&desktop_job)desktop_reclaim();
}
static int task_park(IoRequest *r){
    if(!executing)return IO_FAILED;
    task_yield(r);
    return r->result;
}
static int task_step(void *ctx,Engine *e){
    IoTask *t=ctx;
    IoRequest *r=t->wait;
    if(r){
        if(r->cap<e->delay)e->delay=r->cap;
        int rc=io_resume(r,e);
        if(!rc)return IO_PENDING;
        r->result=rc;
        t->wait=NULL;
    }
    executing=t;
    io_in_task=1;
    io_switch(&t->sp);
    io_in_task=0;
    executing=NULL;
    if(*t->base!=IO_GUARD)stop("Device stack overflow");
    if(!t->run)return IO_DONE;
    // One resume per pass. Probe a newly parked wait on the following
    // pass before sleeping, even if its interrupt was already consumed.
    e->delay=0;
    return IO_PENDING;
}
static int task_prepare(IoTask *t,unsigned pages){
    if(!t->base){
        t->base=(void *)(UINTN)pages_get(pages,0);
        if(!t->base)return 0;
        t->pages=pages;
        t->sp=io_frame_pages(t->base,pages,task_entry);
    }
    return pages<=t->pages;
}
static int task_start_pages(IoTask *t,void *owner,void (*run)(void),unsigned pages){
    if(t->run||!run||!task_prepare(t,pages))return 0;
    if(!io_submit(&t->work,task_step,t,owner))return 0;
    t->run=run;
    return 1;
}
static int task_start(IoTask *t,void *owner,void (*run)(void)){
    return task_start_pages(t,owner,run,IO_STACK_PAGES);
}

struct IoWaiter { IoWaiter *next; void *id; unsigned ready; IoWork *wake; };
static inline void *io_identity(void){return executing?(void *)executing:(void *)&pending_io;}
static int lock_step(void *ctx,Engine *e){
    (void)e;
    IoWaiter *w=ctx;
    if(w->ready)return IO_DONE;
    io_listen(&w->wake);
    return IO_PENDING;
}
void io_lock(IoMutex *m){
    void *id=io_identity();
    if(!m->holder||m->holder==id){
        m->holder=id;m->depth++;return;
    }
    IoWaiter waiter={.id=id};
    if(m->tail)m->tail->next=&waiter;
    else m->head=&waiter;
    m->tail=&waiter;
    IoRequest request={lock_step,&waiter,NULL,INT64_MAX,IO_PENDING};
    if(!io_park||io_park(&request)!=IO_DONE)stop("I/O lock handoff");
}
void io_unlock(IoMutex *m){
    if(m->holder!=io_identity())stop("Invalid I/O owner");
    if(--m->depth)return;
    IoWaiter *w=m->head;
    if(!w){m->holder=NULL;return;}
    m->head=w->next;
    if(!m->head)m->tail=NULL;
    m->holder=w->id;m->depth=1;w->ready=1;
    io_signal(&w->wake);
}
