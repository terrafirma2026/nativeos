// Each worker owns its stack and counters. Only the foreground submits work.
#include "core/cpu/samples.h"
_Alignas(64) unsigned char pi_stacks[PI_CPUS-1][16384];
static struct WorkerPort {
    _Alignas(64) unsigned target,request;
    _Alignas(64) uint64_t samples,busy;
    unsigned value;
} ports[PI_CPUS];
extern void pi_secondary(void);

static void workers_start(void){
    if(!hw.gic||!hw.cpu)return;
    for(unsigned i=1;i<PI_CPUS;i++){
        uintptr_t *slot=(uintptr_t *)hw.release[i];
        if(!slot||__atomic_load_n(slot,__ATOMIC_RELAXED))continue;
        __atomic_store_n(slot,(uintptr_t)pi_secondary,__ATOMIC_RELEASE);
        __asm__ volatile("dc cvac,%0"::"r"(slot):"memory");
    }
    __asm__ volatile("dsb sy; sev":::"memory");
}

int pi_worker_stats(unsigned id,PiStats *s){
    if(!id||id>=PI_CPUS)return 0;
    struct WorkerPort *p=ports+id;
    if(!__atomic_load_n(&p->target,__ATOMIC_ACQUIRE))return 0;
    s->job=__atomic_load_n(&p->request,__ATOMIC_ACQUIRE);
    s->samples=__atomic_load_n(&p->samples,__ATOMIC_RELAXED);
    s->busy=__atomic_load_n(&p->busy,__ATOMIC_RELAXED);
    s->value=__atomic_load_n(&p->value,__ATOMIC_RELAXED);
    return 1;
}
int pi_work(unsigned id,unsigned op){
    if(!id||id>=PI_CPUS||!op||op>JOB_STOP)return 0;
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
    __asm__ volatile("dsb ishst":::"memory");
    write32(hw.gic+0xf00,(target<<16)|1);
    return 1;
}

// SGI 1 is the only interrupt routed to a worker. Keep IRQs masked and
// consume its acknowledge token here, so a wake just before WFI stays pending.
void pi_worker(unsigned id){
    enable_memory();
    write32(hw.cpu+4,255);write32(hw.cpu,1);
    __asm__ volatile("dsb sy; isb":::"memory");
    struct WorkerPort *p=ports+id;
    unsigned target=read32(hw.gic+0x800)&255;
    __atomic_store_n(&p->target,target,__ATOMIC_RELEASE);
    for(;;){
        __asm__ volatile("dsb sy; wfi":::"memory");
        unsigned ack=read32(hw.cpu+12);
        if((ack&1023)>=1020)continue;
        write32(hw.cpu+16,ack);
        if((ack&1023)!=1)continue;
        unsigned op=__atomic_load_n(&p->request,__ATOMIC_ACQUIRE);
        if(!op)continue;
        uint32_t x=op==JOB_FILTER?0:1,index=0,data[JOB_BATCH+4];
        for(unsigned i=0;i<4;i++)data[i]=0;
        uint64_t start=pi_ticks(),busy=__atomic_load_n(&p->busy,__ATOMIC_RELAXED),count=0;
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
            __atomic_store_n(&p->busy,busy+pi_ticks()-start,__ATOMIC_RELAXED);
            if(op==JOB_BENCH)break;
            op=__atomic_load_n(&p->request,__ATOMIC_ACQUIRE);
        }
        __atomic_store_n(&p->request,JOB_IDLE,__ATOMIC_RELEASE);
    }
}
