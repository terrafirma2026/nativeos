#ifndef NATIVE_CPU_TOPOLOGY_H
#define NATIVE_CPU_TOPOLOGY_H
#include <stdint.h>
// Logical IDs are stable for this boot. CPU 0 always owns the foreground.
// The real-mode startup code checks the initial eight-bit APIC ID.
enum { CPU_LIMIT=64 };
typedef struct {uint32_t package,core,thread,apic;} CpuLocation;
typedef struct {
    CpuLocation location[CPU_LIMIT];
    unsigned count,cores,packages;
} CpuTopology;

static inline int topology_add(CpuTopology *t,CpuLocation cpu){
    if(t->count>=CPU_LIMIT||cpu.apic>=255)return 0;
    int package=1,core=1;
    for(unsigned i=0;i<t->count;i++){
        const CpuLocation *p=t->location+i;
        if(p->apic==cpu.apic)return 0;
        if(p->package!=cpu.package)continue;
        package=0;
        if(p->core==cpu.core)core=0;
    }
    t->location[t->count++]=cpu;
    t->packages+=package;t->cores+=core;
    return 1;
}
#endif
