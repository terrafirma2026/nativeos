// Dell development profile only. Measure the live predicate without consuming
// work. The compiler barrier forces a fresh read and emits no instructions.
// GCC otherwise outlines this check only in the cold report path, adding
// a call absent from the hot dispatch and idle paths.
static inline __attribute__((always_inline)) int desktop_runnable(void);
static unsigned desk_busy_sample;
static inline __attribute__((always_inline)) void idle_probe(void){
    __asm__ volatile("":::"memory");
    if(__builtin_expect(desktop_runnable(),0))desk_busy_sample=1;
}
static __attribute__((hot,noinline)) void idle_call(void){idle_probe();}
static __attribute__((hot,noinline)) void empty_call(void){__asm__ volatile("":::"memory");}
static __attribute__((hot,noinline)) void desktop_bench(Report *r){
    enum { N=2048, ROUNDS=101 };
    UINT64 times[3][ROUNDS];
    unsigned count=0;
    for(unsigned attempt=0;attempt<2*ROUNDS&&count<ROUNDS;attempt++){
        bench_yield();
        if(desk.pending)continue;
        desk_busy_sample=0;
        UINT64 samples[3];
        for(unsigned k=0;k<3;k++){
            unsigned path=(k+attempt)%3;
            UINT64 start=ordered_time();
            if(!path)for(unsigned i=0;i<N;i++)idle_probe();
            else if(path==1)for(unsigned i=0;i<N;i++)idle_call();
            else for(unsigned i=0;i<N;i++)empty_call();
            samples[path]=ordered_time()-start;
        }
        if(desk_busy_sample||desk.pending)continue;
        for(unsigned p=0;p<3;p++){
            unsigned j=count;
            while(j&&times[p][j-1]>samples[p]){times[p][j]=times[p][j-1];j--;}
            times[p][j]=samples[p];
        }
        count++;
    }
    if(count!=ROUNDS){SAY("Desktop busy. Retry when idle.");ENDL();return;}
    SAY("Core 0 | TSC ");DEC(hz);SAY(" Hz | batches ");DEC(count);SAY(" | checks/batch ");DEC(N);ENDL();
    for(unsigned p=0;p<3;p++){
        SAY(!p?"inline":p==1?"called":"empty");
        SAY(" | ticks/batch min median max ");DEC(times[p][0]);SAY(" ");DEC(times[p][ROUNDS/2]);
        SAY(" ");DEC(times[p][ROUNDS-1]);SAY(" | median ns/check ");
        latency_ns(r,latency_ps(times[p][ROUNDS/2],N,hz));ENDL();
    }
}
