// The console sends only bounded job selectors. Each AP owns its counters.
// x86 aligned 32-bit stores publish a versioned snapshot for the BSP.
#ifndef LAB_CORES_H
#define LAB_CORES_H
uint8_t lab_cpu_count(void){return cpu_topology.count;}
static unsigned loads[CPU_LIMIT];
static int worker_snapshot(unsigned k,Worker *out){
    if(!worker_online(k))return 0;
    volatile UINT32 *p=speed_pages[k-1];
    if(!worker_identified(p))return 0;
    volatile Worker *src=(volatile Worker *)(p+JOB_REPLY/4);
    unsigned v=src->seq;
    if(v&1)return 0;
    __asm__ volatile("":::"memory");
    *out=*src;
    __asm__ volatile("":::"memory");
    return v==src->seq;
}
// An SSH future keeps its own deadline and sequence. A cancelled command
// leaves no callback or pointer into the client stack.
static int await_worker(uint64_t now,uint64_t *until,int reply_expected){
    int first=!*until;
    if(first)*until=now+ticks_ms(100);
    if(!tick_before(now,*until)){timer_cancel(&command_wake);return -2;}
    // An unstable snapshot has no future reply guaranteed. Retry it even
    // when command notifications work. Never postpone an earlier check.
    uint64_t due=reply_expected?*until:now+ticks_us(100);
    if(tick_before(*until,due))due=*until;
    if(first||!tick_before(now,command_wake.due)||tick_before(due,command_wake.due))
        timer_set(now,due,&command_wake);
    return 2;
}
int lab_speed_ack(uint32_t *state,uint64_t *until){
    state[2]=speed_confirmed(performance_mode?state[0]:state[0]/100);
    if(state[2]!=cpu_topology.count)return await_worker(ticks(),until,1);
    if(*until)timer_cancel(&command_wake);
    return 1;
}
// 0 reads a snapshot, 1..3 request a job, 4 stops. Core 0 stays in control.
int lab_core(unsigned k,unsigned op,uint64_t *v,uint64_t *ticket){
    if(k>=cpu_topology.count||op>JOB_STOP||(!k&&op))return 0;
    v[0]=loads[k];
    if(!k){v[1]=cpu_topology.location[0].hardware_id;return 1;}
    if(!worker_online(k))return 0;
    Worker w={0};
    if(!worker_snapshot(k,&w))return await_worker(ticks(),ticket,0);
    volatile UINT32 *p=speed_pages[k-1],*command=p+JOB_REQUEST/4;
    v[1]=p[AP_ID/4];
    if(op&&!ticket[1]){
        if((op!=JOB_STOP&&(w.active||w.ack!=*command))||
           (w.ack!=*command&&(*command&255)==JOB_INFER)){
            if(*ticket)timer_cancel(&command_wake);
            return -1;
        }
        UINT32 word=((*command+256)&~255u)|op;
#ifdef NATIVE_TRACE
        if(capture.active&&op!=JOB_STOP){
            capture.worker[k]=ordered_time();
            capture.command[k]=word;
        }
#endif
        worker_publish(p,JOB_REQUEST,word);
        ticket[1]=word;
    }
    if(op&&w.ack!=ticket[1])return await_worker(ticks(),ticket,1);
#ifdef NATIVE_TRACE
    if(op&&op!=JOB_STOP&&capture.command[k]==w.ack){
        trace_interval(TR_WORKER,capture.worker[k],w.started);
        capture.worker[k]=0;
    }
#endif
    if(*ticket)timer_cancel(&command_wake);
    v[2]=w.active;v[3]=w.last;v[4]=w.samples;v[5]=w.elapsed;
    v[6]=w.worst;v[7]=w.value;v[8]=hz;
    return 1;
}
#endif
