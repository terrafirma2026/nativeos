// A synchronous caller borrows its own stack record until completion.
// A ready probe never needs a submission record or stack switch.
typedef int (*IoStep)(void *,Engine *);
typedef struct {
    IoStep step;
    void *ctx,*owner;
    UINT64 cap;
    int result;
} IoRequest;
static int (*io_park)(IoRequest *);
static void (*io_checkpoint)(void *owner);
static IoRequest *pending_io;
void device_turn(void);
#include "work.h"
#include "mutex.h"
// Reuse hardware sequence numbers. No clock read or counter store per block.
static inline void io_batch(void *owner,unsigned serial){
    if(!(serial&7)&&io_checkpoint)io_checkpoint(owner);
}
static inline int io_resume(IoRequest *r,Engine *e){
    return r->step(r->ctx,e);
}
static int io_await(IoStep step,void *ctx,void *owner){
    if(io_busy(owner))return IO_FAILED;
    Engine e={ticks(),INT64_MAX};
    int rc=step(ctx,&e);
    if(rc)return rc;
    IoRequest request={step,ctx,owner,INT64_MAX,IO_PENDING};
    return io_park?io_park(&request):IO_FAILED;
}
typedef struct {Probe probe;void *ctx;UINT64 end;IoWork **signal;} ProbeWait;
static int probe_step(void *ctx,Engine *e){
    ProbeWait *w=ctx;
    int rc=engine_poll(e,w->probe,w->ctx,w->end);
    if(!rc)io_listen(w->signal);
    return rc;
}
static int park_on(Probe probe,void *ctx,void *owner,UINT64 end,UINT64 interval,IoWork **signal){
    ProbeWait w={probe,ctx,end,signal};
    IoRequest request={probe_step,&w,owner,interval,IO_PENDING};
    return io_park?io_park(&request):IO_FAILED;
}
static inline int park_probe(Probe probe,void *ctx,void *owner,UINT64 end,UINT64 interval){
    return park_on(probe,ctx,owner,end,interval,NULL);
}
static inline int io_probe(Probe probe,void *ctx,void *owner,UINT64 end,UINT64 interval){
    if(io_busy(owner))return IO_FAILED;
    int rc=probe(ctx);
    return rc?rc:park_probe(probe,ctx,owner,end,interval);
}
// Snapshot before probing so an IRQ racing the first read stays visible.
// A shared vector can wake us spuriously. Only the device proves completion.
typedef struct {
    ProbeWait wait;
    volatile uintptr_t *irq;
    uint64_t seen;
} IrqWait;
static int irq_probe_step(void *ctx,Engine *e){
    IrqWait *w=ctx;
    if(engine_event(e,&w->seen,*w->irq,w->wait.end))return probe_step(&w->wait,e);
    io_listen(w->wait.signal);
    return IO_PENDING;
}
static inline int io_irq_probe(Probe probe,void *ctx,void *owner,volatile uintptr_t *irq,unsigned lane,UINT64 end){
    if(io_busy(owner))return IO_FAILED;
    IrqWait w={.wait={probe,ctx,end,&io_slots[lane]},.irq=irq,.seen=*irq};
    int rc=probe(ctx);
    if(rc)return rc;
    IoRequest r={irq_probe_step,&w,owner,INT64_MAX,IO_PENDING};
    return io_park?io_park(&r):IO_FAILED;
}
static int delay_step(void *ctx,Engine *e){
    if(!engine_until(e,*(UINT64 *)ctx))return IO_DONE;
    io_listen(NULL);
    return IO_PENDING;
}
static void io_settle(void *owner,UINT64 delta){
    if(!delta)return;
    UINT64 due=ticks()+delta;
    IoRequest request={delay_step,&due,owner,delta,IO_PENDING};
    if(io_park)io_park(&request);
}
static inline void io_delay(UINT64 delta){io_settle(NULL,delta);}
typedef struct {
    volatile void *ptr;
    UINT32 mask,want,bytes,value;
} RegisterCheck;
static int register_probe(void *ctx){
    RegisterCheck *r=ctx;
    r->value=r->bytes==1?*(volatile UINT8 *)r->ptr:*(volatile UINT32 *)r->ptr;
    if(r->bytes==4&&r->value==~0u)return IO_FAILED;
    return (r->value&r->mask)==r->want;
}
static inline int register_match(RegisterCheck *r,void *owner,UINT64 timeout,UINT64 step){
    if(io_busy(owner))return 0;
    // A ready register pays one MMIO read and no clock read.
    int rc=register_probe(r);
    if(rc)return rc==IO_DONE;
    // Keep the address-taken record on the pending branch. This lets GCC
    // eliminate the stack frame and record stores on the ready path.
    RegisterCheck pending=*r;
    rc=park_probe(register_probe,&pending,owner,ticks()+timeout,step);
    r->value=pending.value;
    return rc==IO_DONE;
}
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noipa))
#else
__attribute__((noinline))
#endif
static int io_register(volatile void *ptr,unsigned bytes,UINT32 mask,UINT32 want,
                                              UINT64 timeout,UINT64 step){
    RegisterCheck r={ptr,mask,want,bytes,0};
    return register_match(&r,NULL,timeout,step);
}
