// Optional x64 diagnostic build. Only the boot core foreground owns samples.
// An IRQ publishes a timestamp only. Workers already publish their own start.
#pragma once
#include "timers/gap.h"
#include "timers/ordered.h"
#include "cpu/topology.h"

enum {
    TR_READ,TR_RETIRE,TR_ECHO,TR_POINTER,TR_COST,
    TR_IRQ_CQ,TR_IRQ_CALLBACK,TR_WORKER,TR_DEFERRED,TR_DIRECT,TR_COUNT
};
typedef struct {
    Gaps path[TR_COUNT];
    uint64_t pointer,worker[CPU_LIMIT],request,seen,irq;
    unsigned command[CPU_LIMIT],ticket,unpaired,invalid,cycles,active;
} EngineTrace;
static EngineTrace capture;
volatile uint64_t trace_nv_stamp;
volatile unsigned trace_nv_armed;

static inline uint64_t cycle_stamp(int active);
static inline uint64_t trace_clock(void){return cycle_stamp(capture.cycles);}
static inline uint64_t trace_begin(unsigned path){
    return capture.active&&capture.path[path].count<GAP_SAMPLES?trace_clock():0;
}
static inline void trace_interval(unsigned path,uint64_t start,uint64_t end){
    if(!capture.active||!start)return;
    if(tick_before(end,start)){capture.invalid++;return;}
    store_gap(capture.path+path,end-start);
}
static inline void trace_end(unsigned path,uint64_t start){
    if(start&&capture.active)trace_interval(path,start,trace_clock());
}
static void trace_start(int cycles){
    trace_nv_armed=0;
    // Reset metadata only. Previous values are outside the new sample count.
    for(unsigned i=0;i<TR_COUNT;i++)capture.path[i].count=capture.path[i].worst=0;
    for(unsigned k=0;k<CPU_LIMIT;k++)capture.worker[k]=0;
    capture.pointer=capture.request=capture.irq=0;
    capture.ticket=capture.unpaired=capture.invalid=0;
    capture.cycles=cycles;
    capture.active=1;
}
static void trace_stop(void){
    trace_nv_armed=0;
    capture.request=capture.irq=0;
    capture.active=0;
}
// One BSP request at a time. Never pair an IRQ to an unrelated queue, a
// previous generation, or a completion already visible before IRQ entry.
static inline void trace_submit(unsigned ticket,uint64_t seen){
    capture.ticket=ticket;
    capture.seen=seen;
    capture.irq=trace_nv_stamp=0;
    trace_nv_armed=!capture.cycles;
    capture.request=trace_clock();
}
static inline void trace_completion(uint64_t seen){
    uint64_t end=trace_clock();
    trace_nv_armed=0;
    trace_interval(TR_READ,capture.request,end);
    if(capture.cycles)return;
    uint64_t irq=trace_nv_stamp;
    if(seen-capture.seen!=1||!irq||tick_before(irq,capture.request)||tick_before(end,irq)){
        capture.unpaired++;
        return;
    }
    capture.irq=irq;
    trace_interval(TR_IRQ_CQ,irq,end);
}
static inline void trace_retire(unsigned ticket,int success){
    if(!capture.active||!capture.request||ticket!=capture.ticket)return;
    trace_nv_armed=0;
    if(success)trace_end(TR_RETIRE,capture.request);
    else capture.irq=0;
    capture.request=0;
}
static inline void trace_callback(unsigned ticket){
    if(capture.irq&&ticket==capture.ticket){
        trace_interval(TR_IRQ_CALLBACK,capture.irq,ordered_time());
        capture.irq=0;
    }
}
