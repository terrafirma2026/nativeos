#include <assert.h>
#define NATIVE_X64_HOST 1
#define NATIVE_TRACE 1
#define NATIVE_BSP_QUEUE 1
#include "core/trace.h"
#include "core/timers/queue.h"
#include "services/reports/commands.h"
static inline uint64_t cycle_stamp(int active){assert(!active);return ordered_time();}

static unsigned calls;
static uint64_t stamp(void){return 108;}
static TIMER_IRQ_FN void fire(NativeTimer *t,uint64_t late){
    (void)t;
    calls+=(unsigned)late;
}
int main(void){
    assert(lab_board_command("trace start",11,0)==79);
    assert(lab_board_command("trace cycles",12,0)==80);
    assert(lab_board_command("trace stop",10,0)==81);
    assert(lab_board_command("trace",5,0)==82&&!lab_board_command("trace",5,1));
    assert(!trace_begin(TR_ECHO));
    trace_start(0);
    trace_submit(42,UINT64_MAX);
    trace_nv_stamp=ordered_time();
    trace_completion(0);
    assert(!trace_nv_armed&&capture.path[TR_IRQ_CQ].count==1);
    trace_retire(41,1);
    assert(!capture.path[TR_RETIRE].count);
    trace_retire(42,1);
    trace_retire(42,1);
    trace_callback(41);
    assert(!capture.path[TR_IRQ_CALLBACK].count);
    trace_callback(42);
    trace_callback(42);
    assert(capture.path[TR_RETIRE].count==1&&capture.path[TR_IRQ_CALLBACK].count==1);
    for(unsigned i=0;i<4;i++){
        trace_submit(43,5);
        if(i==0)trace_nv_stamp=capture.request-1;
        if(i==1)trace_nv_stamp=capture.request+UINT64_C(10000000000);
        if(i==2)trace_nv_stamp=ordered_time();
        trace_completion(i==2?7:6);
        trace_retire(43,1);
    }
    assert(capture.unpaired==4&&capture.path[TR_IRQ_CQ].count==1);
    assert(capture.path[TR_READ].count==5&&capture.path[TR_IRQ_CALLBACK].count==1);
    TimerQueue q={0};
    NativeTimer a={.mode=TIMER_DIRECT,.fire=fire},b={.fire=fire};
    queue_set(&q,1,100,&a);queue_set(&q,1,101,&b);
    uint64_t now=103;
    queue_irq(&q,&now,stamp);
    queue_take(&q,108);
    queue_run(&q,stamp);
    assert(calls==10&&capture.path[TR_DIRECT].worst==3&&capture.path[TR_DEFERRED].worst==7);
    trace_interval(TR_POINTER,10,9);
    assert(capture.invalid==1);
    for(unsigned i=1;i<=GAP_SAMPLES+1;i++)trace_interval(TR_ECHO,1,1+i);
    Gaps *g=capture.path+TR_ECHO;
    assert(g->count==1000&&g->worst==1000&&percentile(g,99)==990&&!trace_begin(TR_ECHO));
    trace_submit(44,6);
    trace_stop();
    trace_retire(44,1);
    trace_interval(TR_READ,1,5);
    assert(!trace_nv_armed&&capture.path[TR_READ].count==5);
    trace_start(0);
    assert(!capture.request&&!g->count&&!g->worst&&!capture.unpaired&&!capture.invalid);
    trace_end(TR_COST,trace_begin(TR_COST));
    assert(capture.path[TR_COST].count==1);
}
