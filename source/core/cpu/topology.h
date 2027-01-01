#ifndef NATIVE_CPU_TOPOLOGY_H
#define NATIVE_CPU_TOPOLOGY_H
#include <stdint.h>
// Logical IDs are stable for this boot. CPU 0 always owns the foreground.
// hardware_id is the architecture routing ID. It is never an array index.
enum { CPU_LIMIT=64 };
typedef struct {uint32_t package,core,thread,hardware_id;} CpuLocation;
typedef struct {
    CpuLocation location[CPU_LIMIT];
    unsigned count,cores,packages;
} CpuTopology;

static inline void topology_init(CpuTopology *t,CpuLocation boot){
    t->location[0]=boot;
    t->count=t->cores=t->packages=1;
}
static inline int topology_add(CpuTopology *t,CpuLocation cpu){
    if(t->count>=CPU_LIMIT)return 0;
    int package=1,core=1;
    for(unsigned i=0;i<t->count;i++){
        const CpuLocation *p=t->location+i;
        if(p->hardware_id==cpu.hardware_id)return 0;
        if(p->package!=cpu.package)continue;
        package=0;
        if(p->core==cpu.core)core=0;
    }
    t->location[t->count++]=cpu;
    t->packages+=package;t->cores+=core;
    return 1;
}
#endif
