// Driver-owned records. An owner is the resource with exclusive completion
// rights (for instance a controller ring), not the calling application.
// A live owner is runnable or parked. Only the foreground changes either list.
typedef struct IoWork {
    struct IoWork *next;
    IoStep step;
    void *ctx,*owner;
    int result;
    UINT64 due;
    struct IoWork **prev,**signal;
} IoWork;
static IoWork *io_work;
static IoWork *io_incoming,*io_sleep,*io_running;
static UINT64 io_due;
static void *io_granted;
static int io_in_task,io_again;
// A step may sleep until its deadline or an exclusive completion. A task
// may probe before it yields, so only the parked step can arm a signal.
static inline int io_listen(IoWork **signal){
    if(io_running&&!io_in_task&&(!signal||!*signal)){
        io_running->signal=signal;
        io_running->prev=&io_sleep;
        return 1;
    }
    return 0;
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
    if(w->signal)*w->signal=w;
}
static void io_ready(IoWork *w){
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
// Only outstanding interrupt waits have a counter here. The ISR owns the
// sequence. Unlink before resuming any stack that holds an edge record.
typedef struct IoEdge {
    struct IoEdge *next;
    volatile uintptr_t *seq;
    uintptr_t seen;
    IoWork *wake;
} IoEdge;
static IoEdge *io_edges,*io_arming;
static inline void io_watch(IoEdge *edge,volatile uintptr_t *seq,uintptr_t seen){
    if(io_listen(&edge->wake)){
        edge->seq=seq;edge->seen=seen;
        io_arming=edge;
    }
}
static void io_collect(UINT64 now){
    IoEdge **at=&io_edges;
    while(*at){
        IoEdge *edge=*at;
        IoWork *w=edge->wake;
        if(w&&*edge->seq==edge->seen&&(int64_t)(w->due-now)>0){
            at=&edge->next;continue;
        }
        *at=edge->next;
        if(w)io_ready(w);
    }
}
// Test before a doorbell or destructive probe. A running task may use
// its own ring and any unclaimed resource. Only a resumable task can
// coordinate child work. A raw step remains restricted to its own ring.
static __attribute__((noinline)) int io_conflict(void *owner){
    if(pending_io&&pending_io->owner==owner)return 1;
    if(io_granted&&(!io_in_task||owner==io_granted))return owner!=io_granted;
    for(IoWork *p=io_work;p;p=p->next)if(p->owner==owner)return 1;
    for(IoWork *p=io_incoming;p;p=p->next)if(p->owner==owner)return 1;
    for(IoWork *p=io_sleep;p;p=p->next)if(p->owner==owner)return 1;
    return 0;
}
static inline int io_busy(void *owner){
    // Keep the list walk out of the common single-caller path.
    if(!owner||!((uintptr_t)io_work|(uintptr_t)io_sleep|(uintptr_t)pending_io))return 0;
    return io_conflict(owner);
}
static int io_submit(IoWork *w,IoStep step,void *ctx,void *owner){
    if(!owner||!step||(io_granted&&!io_in_task)||(pending_io&&pending_io->owner==owner))return 0;
    for(IoWork *p=io_work;p;p=p->next)
        if(p==w||p->owner==owner)return 0;
    IoWork **queue=io_granted?&io_incoming:&io_work;
    if(io_granted)for(IoWork *p=io_incoming;p;p=p->next)
        if(p==w||p->owner==owner)return 0;
    for(IoWork *p=io_sleep;p;p=p->next)
        if(p==w||p->owner==owner)return 0;
    *w=(IoWork){.next=*queue,.step=step,.ctx=ctx,.owner=owner};
    io_due=0;
    *queue=w;
    return 1;
}
// Collect the earliest wake during dispatch. A submission or a completed
// dependency makes the list runnable until the next pass.
static inline UINT64 io_window(UINT64 now,UINT64 delay){
    if(io_again&&io_live())return 0;
    if(io_sleep){
        UINT64 left=io_sleep->due-now;
        if((int64_t)left<=0)return 0;
        if(left<delay)delay=left;
    }
    if(!io_work)return delay;
    return io_due?remaining(now,delay,io_due):0;
}
static void io_advance(Engine *e){
    io_again=0;
    if(io_edges)io_collect(e->now);
    while(io_sleep&&(int64_t)(io_sleep->due-e->now)<=0)io_ready(io_sleep);
    if(!io_work){e->delay=io_window(e->now,e->delay);return;}
    IoWork **at=&io_work;
    int finished=0;
    UINT64 next=INT64_MAX;
    while(*at){
        IoWork *w=*at;
        Engine turn={e->now,INT64_MAX};
        io_arming=NULL;
        io_running=w;
        io_granted=w->owner;
        int rc=w->step(w->ctx,&turn);
        io_granted=NULL;
        io_running=NULL;
        if(rc){
            *at=w->next;
            w->next=NULL;
            w->result=rc;
            finished=1;
        }else if(w->prev&&turn.delay){
            *at=w->next;
            io_insert(w,e->now+turn.delay);
            if(io_arming){io_arming->next=io_edges;io_edges=io_arming;}
        }else{
            w->prev=w->signal=NULL;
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
    io_due=next?e->now+next:0;
    e->delay=finished?0:io_window(e->now,e->delay);
}
