// Two independent hardware queues share one worker interrupt. Exercise the
// real producer and worker. Only the local APIC and hardware tags are mocked.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#define WORKER_TEST
static uint64_t now;
static uint64_t ordered_time(void){return now;}
#include "core/cpu/worker.c"
static _Alignas(4096) uint32_t page[1024];
static volatile uint32_t *speed_pages[3]={page};
static unsigned speed_sequence,probes,wakes,barriers;
enum {worker_count=3};
static const struct {unsigned count;} cpu_topology={4};
static int workers_complete(void){return 0;}
static unsigned performance_mode;
static int busy;
static int speed_icr_idle(void){probes++;return !busy;}
static void fence(void){barriers++;}
static void speed_deliver(uint32_t dest,uint32_t vector){
    assert(!busy&&dest==7&&vector==VECTOR_WORKER);
    assert(page[AP_QUEUE_REQ/4]==wakes+1);
    ++wakes;
}
#include "core/cpu/port.h"
typedef struct {int submitted,ready,probes;uint64_t due;} Device;
static int probe(void *ctx,unsigned events,Engine *e){
    Device *q=ctx;
    q->probes++;
    if(events&OWNER_SUBMIT)q->submitted++;
    if(q->ready)return IO_DONE;
    if(!tick_before(e->now,q->due))return IO_TIMEOUT;
    engine_due(e,q->due);
    return IO_PENDING;
}
static void run(void){worker_step((uint8_t *)page);}
static unsigned reviews;
static void review(void *ctx,uint64_t t){assert(ctx&&t==now);reviews++;}
int main(void){
    Device a={.due=150},b={.due=120};
    QueueOwner slow={.context=&a,.step=probe,.late_irq=review},fast={.context=&b,.step=probe};
    OwnerReply x,y,z;
    page[AP_ID/4]=7;
    page[AP_HINT/4]=UINT32_MAX;
    assert(!owner_post(&slow,&x,160));
    assert(owner_bind(&slow,page)&&!owner_bind(&slow,page)&&owner_bind(&fast,page));
    busy=1;
    assert(!owner_post(&slow,&x,160)&&!owner_busy(&slow));
    run();
    assert(!a.probes&&!wakes&&probes==1);
    busy=0;now=100;
    assert(owner_post(&slow,&x,160)&&owner_post(&fast,&y,160));
    assert(!owner_post(&slow,&z,160)&&wakes==2);
    run();
    assert(a.submitted==1&&b.submitted==1&&page[AP_QUEUE_ACK/4]==2);
    Engine e={105,5};
    assert(owner_join(&x,&e)==IO_PENDING&&e.delay==5);
    for(int i=0;i<25;i++)run();
    assert(a.probes==1&&b.probes==1);
    b.ready=1;
    page[AP_QUEUE_IRQ/4]++;run();
    assert(owner_busy(&slow)&&!owner_busy(&fast)&&owner_join(&y,&e)==IO_DONE);
    assert(page[AP_QUEUE_DONE/4]==1&&!owner_replied(&x)&&owner_irqs(&fast)==1);
    b.ready=0;
    page[AP_HINT/4]=0;
    assert(owner_post(&fast,&z,115)&&barriers==1);
    run();
    e=(Engine){115,100};
    assert(owner_join(&y,&e)==IO_FAILED&&owner_join(&z,&e)==IO_TIMEOUT);
    assert(owner_busy(&fast)&&!owner_post(&fast,&y,130));
    now=120;run();
    assert(owner_replied(&z)&&fast.result==IO_TIMEOUT&&owner_busy(&slow));
    a.ready=1;now=150;run();
    e=(Engine){160,100};
    assert(owner_join(&x,&e)==IO_DONE&&!owner_busy(&slow)&&!owner_busy(&fast));
    assert(page[AP_QUEUE_DONE/4]==3&&a.submitted==1&&b.submitted==2);
    assert(!owner_recheck(&fast)&&owner_recheck(&slow)&&!owner_recheck(&slow));
    assert(owner_busy(&slow)&&!owner_post(&slow,&z,180));
    run();
    assert(!owner_busy(&slow)&&reviews==1&&owner_join(&x,&e)==IO_DONE&&a.submitted==1);
    assert(!((WorkerPrivate *)((uint8_t *)page+JOB_PRIVATE))->queue.head);
    puts("PASS two queues on one worker, shared IRQ, independent timeouts and out-of-order joins");
}
