#include <stdio.h>
#include <assert.h>
#include <stdint.h>
#define WORKER_TEST
static uint64_t now;
static uint64_t ordered_time(void){return ++now;}
#include "core/cpu/worker.c"
static uint8_t page[4096] __attribute__((aligned(4096)));
static int arrivals;
static void mark(NativeTimer *t,uint64_t late){
    assert(now>=t->due&&late==now-t->due);
    arrivals++;
    if(arrivals==1){
        WorkerPrivate *local=(WorkerPrivate *)(page+JOB_PRIVATE);
        assert(queue_set(&local->queue,now,now,t));
    }
}
int main(void){
    uint32_t *cmd=(uint32_t *)(page+JOB_REQUEST);
    Worker *w=(Worker *)(page+JOB_REPLY);
    WorkerPrivate *local=(WorkerPrivate *)(page+JOB_PRIVATE);
    assert((uintptr_t)w%CACHE_LINE==0&&(uintptr_t)local==(uintptr_t)w+CACHE_LINE);
    local->history[0]=123;
    *(uint64_t *)(page+JOB_CLOCK)=10;
    assert(!worker_step(page));
    *cmd=257;
    assert(worker_step(page)&&w->active==1&&w->samples==1024);
    uint32_t a=1;
    for(int i=0;i<1024;i++)a=next_sample(a);
    assert(w->value==a&&local->history[0]==123);
    *cmd=516;assert(!worker_step(page)&&w->samples==1024&&w->elapsed==1);
    Simd *caps=(Simd *)(page+JOB_SIMD);
    caps->verified=SIMD_SSE2;
    *cmd=770;assert(worker_step(page)&&w->samples==1024);
    uint32_t sum=0;
    for(int i=1;i<=1024;i++){
        int weights[5]={1,4,6,4,1},result=0;
        for(int j=0;j<5;j++)if(i>j)result+=weights[j]*(((i-j)*257)&65535);
        sum+=result>>4;
    }
    assert(w->value==sum);
    for(unsigned j=0;j<4;j++)assert(local->history[j]==((1021+j)*257&65535));
    *cmd=1028;assert(!worker_step(page));
    *cmd=1283;for(int i=0;i<9;i++)assert(worker_step(page));
    assert(!worker_step(page)&&w->samples==10240&&w->elapsed==10&&w->busy==12);
    assert(!worker_step(page)&&!(w->seq&1)&&w->last==3&&w->ack==1283);
    assert(local->queue.fired==1&&!local->queue.head&&!local->alarm);
    *cmd=0x603;assert(worker_step(page)&&local->queue.head==&local->stop);
    *cmd=0x704;assert(!worker_step(page)&&!local->queue.head&&!local->alarm);
    assert(local->queue.fired==1);
    puts("PASS worker-local deadline callback and stop cancellation");
    if(__builtin_cpu_supports("avx2")){
        uint32_t p[JOB_BATCH+4]={21,22,23,24};
        for(uint32_t seed=0;seed<65536;seed+=997){
            uint32_t sum=fir_stream_avx2(p,seed);
            for(unsigned i=0;i<4;i++)assert(p[i]==21+i);
            for(unsigned i=1;i<=JOB_BATCH;i++)assert(p[i+3]==((seed+i*257)&65535));
            assert(sum==fir_scalar(p));
        }
        puts("PASS AVX2 input lanes, wrap, preserved history and scalar FIR sums");
    }
    for(unsigned path=0;path<FIR_PATHS;path++){
        if(path==FIR_AVX2&&!__builtin_cpu_supports("avx2"))continue;
        if(path==FIR_FMA&&!__builtin_cpu_supports("fma"))continue;
        caps->selected=path;
        caps->verified=SIMD_SSE2|(path==FIR_AVX2?SIMD_AVX2:path==FIR_FMA?SIMD_FMA:0);
        *cmd=0x702+path*512;
        uint32_t check=0;
        for(unsigned i=1;i<=JOB_BATCH*70;i++){
            int taps[]={1,4,6,4,1};unsigned v=0;
            for(unsigned j=0;j<5&&j<i;j++)v+=taps[j]*(((i-j)*257)&65535);
            check+=v>>4;
            if(i%JOB_BATCH==0)assert(worker_step(page)&&w->value==check&&w->samples==i);
        }
        *cmd+=258;
        assert(!worker_step(page));
    }
    NativeTimer early={.fire=mark},later={.fire=mark};
    assert(queue_set(&local->queue,now,now+1,&early));
    assert(queue_set(&local->queue,now,now+2,&later));
    assert(worker_step(page)&&arrivals==1);
    assert(!worker_step(page)&&arrivals==3&&!local->queue.head);
    puts("PASS idle worker overlapping deadlines and immediate rearm");
    // No APIC, APIC countdown and TSC deadline must make the same park
    // decision, even if an early IRQ arrives or the assigned job stops.
    uint32_t *irq=(uint32_t *)(page+AP_TIMER_COUNT);
    for(unsigned mode=0;mode<=2;mode++){
        *(uint32_t *)(page+AP_TIMER_MODE)=mode;
        NativeTimer wake={0};
        uint64_t due=now+12;
        assert(queue_set(&local->queue,now,due,&wake));
        assert(worker_step(page)&&local->alarm==due&&!w->active);
        ++*irq;
        assert(worker_step(page)&&local->alarm==due&&local->irq==*irq);
        *cmd=((*cmd+256)&~255u)|JOB_PRNG;
        assert(worker_step(page)&&w->ack==*cmd&&w->active==JOB_PRNG);
        *cmd=((*cmd+256)&~255u)|JOB_STOP;
        assert(worker_step(page)&&w->ack==*cmd&&!w->active&&now<due);
        now=due-2;
        assert(worker_step(page)&&now==due-1);
        assert(!worker_step(page)&&now==due&&!local->queue.head&&!local->alarm);
        assert(!worker_step(page)&&now==due);
    }
    puts("PASS APs stay awake on pending deadlines, park only after jobs and timers drain");
    local->stop=(NativeTimer){.mode=TIMER_DIRECT,.fire=end_benchmark};
    local->expired=0;
    // The mock clock advances once at IRQ entry and once when rearming.
    // One tick short stays pending. Exact expiry on the recheck fires now.
    assert(queue_set(&local->queue,now,now+4,&local->stop));
    worker_timer_irq(page);assert(!local->expired&&now==local->stop.due-2);
    worker_timer_irq(page);
    assert(now==local->stop.due&&local->expired&&local->stop.delivered&&!local->stop.irq_late);
    local->expired=0;
    assert(!worker_step(page)&&!local->expired&&!local->queue.direct);
    puts("PASS worker IRQ expiry before foreground, no replay");
    puts("PASS independent worker job lifecycle, FIR reference, timing and auto-stop");
}
