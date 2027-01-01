// Host-only. Exercise driver ownership independently of the app ABI.
#include <assert.h>
#include <stdio.h>
#include "core/dma.h"
typedef uint64_t UINT64;
typedef int (*IoStep)(void *,Engine *);
static struct { void *owner; } *pending_io;
#include "core/work.h"

typedef struct { EngineChannel lease; uint32_t ticket; int completed; } Channel;
static int retire(void *ctx,Engine *e){
    Channel *ch=ctx;
    if(!ch->completed){engine_due(e,ch->lease.end);return IO_PENDING;}
    if(channel_retire(&ch->lease,ch->ticket))return IO_DONE;
    if(!channel_pending(&ch->lease))channel_quiesce(&ch->lease);
    return IO_FAILED;
}
int main(void){
    IoWork wa={0},wb={0},duplicate={0};
    Channel a={0},b={0};
    assert(io_submit(&wa,retire,&a,&a));
    assert(!io_submit(&duplicate,retire,&a,&a));
    assert(io_submit(&wb,retire,&b,&b));
    a.ticket=channel_begin(&a.lease,100);
    b.ticket=channel_begin(&b.lease,200);
    assert(a.ticket&&b.ticket&&io_busy(&a)&&io_busy(&b));
    Engine engine={10,500};
    io_advance(&engine);
    assert(engine.delay==90 && wa.result==IO_PENDING && wb.result==IO_PENDING);
    assert(io_window(11,500)==89);
    assert(channel_cancel(&a.lease,a.ticket));
    assert(!channel_begin(&a.lease,500));
    b.completed=1;
    io_advance(&engine);
    assert(wb.result==IO_DONE && !io_busy(&b) && io_busy(&a));
    assert(channel_draining(&a.lease) && wa.result==IO_PENDING);
    a.completed=1;
    io_advance(&engine);
    assert(wa.result==IO_FAILED && !channel_busy(&a.lease) && !io_busy(&a));
    uint32_t fresh=channel_begin(&a.lease,600);
    assert(fresh && !channel_retire(&a.lease,a.ticket) && channel_active(&a.lease,fresh));
    assert(channel_retire(&a.lease,fresh) && !io_work && wb.result==IO_DONE);
    puts("PASS independent owners, conflict, DMA detach, late completion");
}
