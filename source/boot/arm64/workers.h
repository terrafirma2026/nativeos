// Each worker owns its stack and counters. Only the foreground submits work.
#include "core/cpu/samples.h"
#include "topology.h"
CpuTopology cpu_topology;
_Alignas(64) unsigned char arm_stacks[ARM_CPUS-1][16384];
static struct WorkerPort {
    _Alignas(64) unsigned target,request;
    _Alignas(64) uint64_t samples,busy;
    unsigned value;
} ports[ARM_CPUS];

int arm_worker_stats(unsigned id,ArmStats *s){
    if(!id||id>=cpu_topology.count)return 0;
    struct WorkerPort *p=ports+id;
    if(!__atomic_load_n(&p->target,__ATOMIC_ACQUIRE))return 0;
    s->job=__atomic_load_n(&p->request,__ATOMIC_ACQUIRE);
    s->samples=__atomic_load_n(&p->samples,__ATOMIC_RELAXED);
    s->busy=__atomic_load_n(&p->busy,__ATOMIC_RELAXED);
    s->value=__atomic_load_n(&p->value,__ATOMIC_RELAXED);
    return 1;
}
int arm_work(unsigned id,unsigned op){
    if(!id||id>=cpu_topology.count||!op||op>JOB_STOP)return 0;
    struct WorkerPort *p=ports+id;
    unsigned target=__atomic_load_n(&p->target,__ATOMIC_ACQUIRE);
    if(!target)return 0;
    unsigned prev=__atomic_load_n(&p->request,__ATOMIC_ACQUIRE);
    if(op==JOB_STOP){
        if(!prev)return 1;
        return __atomic_compare_exchange_n(&p->request,&prev,JOB_STOP,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED)||!prev;
    }
    if(prev)return 0;
    __atomic_store_n(&p->request,op,__ATOMIC_RELEASE);
    worker_signal(target);
    return 1;
}

void arm_worker(unsigned slot){
    enable_memory();
    unsigned id=arm_logical_id(&cpu_topology,slot);
    if(!id)return;
    arm_identify(slot);
    struct WorkerPort *p=ports+id;
    unsigned target=worker_target();
    __atomic_store_n(&p->target,target,__ATOMIC_RELEASE);
    for(;;){
        if(!worker_wake())continue;
        unsigned op=__atomic_load_n(&p->request,__ATOMIC_ACQUIRE);
        if(!op)continue;
        uint32_t x=op==JOB_FILTER?0:1,index=0,data[JOB_BATCH+4];
        for(unsigned i=0;i<4;i++)data[i]=0;
        uint64_t start=arm_ticks(),busy=__atomic_load_n(&p->busy,__ATOMIC_RELAXED),count=0;
        while(op!=JOB_STOP){
            if(op==JOB_FILTER){
                fir_inputs(data,index);
                index=data[JOB_BATCH+3];
                x+=fir_scalar(data);
                for(unsigned i=0;i<4;i++)data[i]=data[JOB_BATCH+i];
            }else x=sample_batch(x);
            count+=JOB_BATCH;
            __atomic_store_n(&p->value,x,__ATOMIC_RELAXED);
            __atomic_store_n(&p->samples,count,__ATOMIC_RELAXED);
            __atomic_store_n(&p->busy,busy+arm_ticks()-start,__ATOMIC_RELAXED);
            if(op==JOB_BENCH)break;
            op=__atomic_load_n(&p->request,__ATOMIC_ACQUIRE);
        }
        __atomic_store_n(&p->request,JOB_IDLE,__ATOMIC_RELEASE);
    }
}
