#pragma once
#include "core/cpu/topology.h"
// Only startup uses physical slots for the board's stacks and release addresses.
// Publish a dense list before any secondary CPU enters its worker.
static inline void arm_topology(CpuTopology *t,unsigned mask){
    topology_init(t,(CpuLocation){.hardware_id=board_mpidr(0)});
    for(unsigned slot=1;slot<ARM_CPUS;slot++)
        if(mask&(1u<<slot))
            topology_add(t,(CpuLocation){.core=slot,.hardware_id=board_mpidr(slot)});
}
static inline unsigned arm_logical_id(const CpuTopology *t,unsigned slot){
    for(unsigned i=1;i<t->count;i++)if(t->location[i].core==slot)return i;
    return 0;
}
