// x86-64 bounded jobs. The boot CPU assigns work to explicit core IDs.
#include "fir.h"
#include "../interrupts/vectors.h"
#include "../owner.h"
#include "../../inference/tile.h"
#ifndef WORKER_TEST
#include "../timers/ordered.h"
#endif
#ifdef NATIVE_INT8
#include "int8_job.h"
#endif

// The generator and the filter share eight lanes. Keep all four history
// samples and mask each new input to 16 bits before the first tap.
static __attribute__((target("avx2"))) uint32_t fir_stream_avx2(uint32_t *p,uint32_t index){
    const __m256i stride=_mm256_set1_epi32(8*257);
    const __m256i mask=_mm256_set1_epi32(65535);
    __m256i next=_mm256_add_epi32(_mm256_set1_epi32(index),
        _mm256_setr_epi32(257,2*257,3*257,4*257,5*257,6*257,7*257,8*257));
    for(unsigned i=0;i<JOB_BATCH;i+=8){
        _mm256_storeu_si256((__m256i *)(p+i+4),_mm256_and_si256(next,mask));
        next=_mm256_add_epi32(next,stride);
    }
    return fir_avx2(p);
}
static inline void process(Worker *w,WorkerPrivate *local,const Simd *simd){
    uint32_t x=w->value;
    if(w->active==JOB_FILTER){
        uint32_t p[JOB_BATCH+4] __attribute__((aligned(32)));
        for(unsigned i=0;i<4;i++)p[i]=local->history[i];
        if(simd->selected==FIR_AVX2&&(simd->verified&SIMD_AVX2))
            x+=fir_stream_avx2(p,w->index);
        else{
            fir_inputs(p,w->index);
            if(simd->selected==FIR_FMA&&(simd->verified&SIMD_FMA))x+=fir_fma(p);
            else x+=(simd->verified&SIMD_SSE2)?fir_sse2(p):fir_scalar(p);
        }
        w->index=p[JOB_BATCH+3];
        for(unsigned i=0;i<4;i++)local->history[i]=p[JOB_BATCH+i];
    }else x=sample_batch(x);
    w->value=x;
    w->samples+=JOB_BATCH;
}
// All worker state fits below the trampoline code in its existing page.
// Only changes of head or an early countdown interrupt reprogram the alarm.
static TIMER_IRQ_FN void worker_alarm(uint8_t *page,WorkerPrivate *local,uint64_t now,NativeTimer *next){
    uint64_t when=next?next->due:0;
    uint32_t irq=*(volatile uint32_t *)(page+AP_TIMER_COUNT);
    if(next){
        if(!tick_before(now,when))return;
        if(when<now)when=UINT64_MAX;
    }
    if(local->alarm==when&&local->irq==irq)return;
    uint64_t previous=local->alarm;
    local->alarm=when;local->irq=irq;
    // An expired one-shot clears itself. Allow a late countdown IRQ to
    // arrive instead of writing zero while it is being delivered.
    if(!when&&(!previous||!tick_before(now,previous)))return;
#ifndef WORKER_TEST
    uint32_t mode=*(uint32_t *)(page+AP_TIMER_MODE);
    if(mode==2){
        __asm__ volatile("wrmsr"::"c"(0x6e0u),"a"((uint32_t)when),"d"((uint32_t)(when>>32)):"memory");
    }else if(mode==1){
        uint32_t count=when?apic_count(when-now,*(uint64_t *)(page+JOB_CLOCK),*(uint32_t *)(page+AP_LAPIC_HZ)):0;
        if(*(uint32_t *)(page+AP_X2APIC))
            __asm__ volatile("wrmsr"::"c"(0x838u),"a"(count),"d"(0):"memory");
        else *(volatile uint32_t *)(uintptr_t)0xfee00380=count;
    }
#endif
}
static inline void worker_arm(uint8_t *page,WorkerPrivate *local,uint64_t now){
    worker_alarm(page,local,now,local->queue.head);
}
_Static_assert(offsetof(WorkerPrivate,queue.direct)==TIMER_DIRECT_COUNT,"worker timer offset");
TIMER_IRQ_FN void worker_timer_irq(uint8_t *page){
    WorkerPrivate *local=(WorkerPrivate *)(page+JOB_PRIVATE);
    uint64_t now=ordered_time();
    NativeTimer *next=queue_irq(&local->queue,&now,ordered_time);
    if(next)worker_alarm(page,local,now,next);
}
static TIMER_IRQ_FN void end_benchmark(NativeTimer *t,uint64_t late){
    (void)late;
    WorkerPrivate *local=(WorkerPrivate *)((uint8_t *)t-offsetof(WorkerPrivate,stop));
    local->expired=1;
}
static int worker_timers(uint8_t *page,WorkerPrivate *local,uint64_t now){
    TimerQueue *q=&local->queue;
    if(queue_take(q,now)){
        queue_run(q,ordered_time);
        q->woke=0;
        // A callback may have queued immediate work or crossed a deadline.
        if(q->head)now=ordered_time();
    }
    if(q->head&&(!tick_before(now,q->head->due)||now==UINT64_MAX))return 1;
    worker_arm(page,local,now);
    // Keep checking the TSC between jobs even with a hardware one-shot.
    // The AP may park only after the last local deadline leaves the queue.
    return q->head!=NULL;
}
// Readers accept snapshots only between even, matching sequence numbers.
static inline unsigned worker_begin(Worker *w){
    unsigned odd=w->seq+1;
    __atomic_store_n(&w->seq,odd,__ATOMIC_RELAXED);
    __asm__ volatile("":::"memory");
    return odd;
}
static inline void worker_end(Worker *w,unsigned odd){
    __atomic_store_n(&w->seq,odd+1,__ATOMIC_RELEASE);
}
unsigned worker_step(uint8_t *page){
    Worker *w=(Worker *)(page+JOB_REPLY);
    WorkerPrivate *local=(WorkerPrivate *)(page+JOB_PRIVATE);
    // Service only a changed mailbox or local IRQ, never scan DMA rings.
    int serviced=owner_turn(page,&local->queue,ordered_time);
    if(serviced&&!local->queue.head&&local->alarm)
        worker_arm(page,local,ordered_time());
    uint32_t cmd=__atomic_load_n((uint32_t *)(page+JOB_REQUEST),__ATOMIC_ACQUIRE);
    if(cmd==w->ack&&!w->active)
        return local->queue.head?worker_timers(page,local,ordered_time()):0;
    // Leave the command outstanding until the last tile. speed.S then
    // sends the usual reply IPI. No per-tile interrupt or new wait path.
    if(__builtin_expect((cmd&255)==JOB_INFER,0)){
        InferLane *lane=*(InferLane **)(page+AP_INFER);
        uint64_t start=ordered_time();
#ifdef NATIVE_INT8
        if(!lane->started)lane->started=start;
#endif
        // Keep adjacent tiles local while the mailbox and timers are quiet.
        // Yield at every tile boundary if another owner needs the core.
        volatile uint32_t *ap=(volatile uint32_t *)page;
        int more;
        unsigned budget=serviced||local->queue.head?1:8;
        do {
            more=infer_tile(lane);
        }while(more&&--budget&&
               ap[AP_QUEUE_REQ/4]==ap[AP_QUEUE_ACK/4]&&
               ap[AP_QUEUE_IRQ/4]==ap[AP_QUEUE_SEEN/4]&&
               ap[AP_SPEED/4]==ap[AP_ACK/4]);
        uint64_t end=ordered_time();
#ifdef NATIVE_INT8
        if(!more)lane->finished=end;
#endif
        unsigned odd=worker_begin(w);
        w->busy+=end-start;
        if(!more)w->ack=cmd;
        worker_end(w,odd);
        if(!more)__atomic_sub_fetch(&lane->batch->remaining,1,__ATOMIC_ACQ_REL);
        int pending=local->queue.head&&worker_timers(page,local,ordered_time());
        return more||pending;
    }
    Worker *dest=w,copy=*w;
    w=&copy;
    if(cmd!=w->ack){
        unsigned mode=cmd&255;
        if(w->active==JOB_BENCH){
            queue_cancel(&local->queue,&local->stop);
            worker_arm(page,local,ordered_time());
        }
#ifdef NATIVE_INT8
        if(mode==JOB_INT8){
            w->active=mode;
            w->started=i8_run(page)->entered=ordered_time();
            w->elapsed=w->last=w->samples=w->worst=0;
        }else
#endif
        if(mode>=JOB_PRNG&&mode<=JOB_BENCH){
            w->active=w->last=mode;
            w->samples=w->worst=w->elapsed=w->index=0;
            if(mode==JOB_FILTER)for(unsigned i=0;i<4;i++)local->history[i]=0;
            w->value=mode==JOB_FILTER?0:1;
            w->started=ordered_time();
            if(mode==JOB_BENCH){
                local->expired=0;
                local->stop.fire=end_benchmark;
                local->stop.mode=TIMER_DIRECT;
                uint64_t due=w->started+*(uint64_t *)(page+JOB_CLOCK);
                queue_set(&local->queue,w->started,due,&local->stop);
                worker_arm(page,local,w->started);
            }
        }else if(w->active){
            w->active=0;
        }
        w->ack=cmd;
    }
    int pending=0;
    if(w->active){
        uint64_t prev=w->elapsed;
#ifdef NATIVE_INT8
        if(w->active==JOB_INT8){
            if(!i8_step(i8_run(page)))w->active=0;
        }else
#endif
        process(w,local,(const Simd *)(page+JOB_SIMD));
        w->elapsed=ordered_time()-w->started;
        w->busy+=w->elapsed-prev;
        if(w->elapsed-prev>w->worst)w->worst=w->elapsed-prev;
        if(local->queue.head){
            pending=worker_timers(page,local,w->started+w->elapsed);
            if(w->active==JOB_BENCH&&local->expired)w->active=0;
        }
    }else if(local->queue.head)pending=worker_timers(page,local,ordered_time());
    unsigned running=w->active;
    // Keep the odd sequence visible until every result is published.
    w->seq=worker_begin(dest);
    *dest=*w;
    worker_end(dest,w->seq);
    return running||pending;
}
