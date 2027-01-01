// Foreground only. APERF uses the same capability gate as CPU telemetry.
// Guests without that counter report elapsed TSC ticks, never CPU cycles.
static inline UINT64 cycle_stamp(int active){
    if(!active)return ordered_time();
    __asm__ volatile("lfence":::"memory");
    UINT64 value=cpu_counter(0xe8);
    __asm__ volatile("lfence":::"memory");
    return value;
}
static __attribute__((hot,noinline)) void cycle_report(Report *r){
    static const char *const names[]={"counter pair","loop","desktop","timer","USB",
        "audio","Wi-Fi","devices","idle decision","read TSC"};
    enum { PATHS=sizeof names/sizeof *names, N=512, ROUNDS=51 };
    UINT64 samples[PATHS][ROUNDS];
    int active=monitor_cpu.supported&&(monitor_cpu.power.c&1);
    unsigned count=0;
    for(unsigned round=0;round<2*ROUNDS&&count<ROUNDS;round++){
        UINT64 row[PATHS];
        unsigned k=0;
        for(;k<PATHS;k++){
            bench_yield();
            // No foreground dispatch inside the batch. Never consume a wake
            // or admit work on behalf of the real event loop.
            if(timers.woke||desk.pending||power_pending||usb_more||host_returns.first||
               sound.playing||sound.listening||wifi.scanning)break;
            unsigned path=(round+k)%PATHS;
            UINT64 now=ticks(),cap=hz;
            UINT64 start=cycle_stamp(active);
            // The memory clobber forces a fresh decision every iteration.
#define SAMPLE(id,expr) case id: for(unsigned i=0;i<N;i++){ \
                __asm__ volatile(""::"r"((UINT64)(expr)):"memory"); } break
            switch(path){
                case 0:break;
                SAMPLE(1,now);
                SAMPLE(2,(idle_probe(),now));
                SAMPLE(3,timer_delay(now,cap));
                SAMPLE(4,usb_window(now,cap,0));
                SAMPLE(5,audio_delay(now,cap));
                SAMPLE(6,radio_window(now,cap));
                SAMPLE(7,device_delay(now,cap,0));
                SAMPLE(8,engine_delay(now,0,0));
                SAMPLE(9,ticks());
            }
#undef SAMPLE
            row[path]=cycle_stamp(active)-start;
        }
        if(k!=PATHS)continue;
        for(unsigned p=0;p<PATHS;p++){
            unsigned j=count;
            while(j&&samples[p][j-1]>row[p]){samples[p][j]=samples[p][j-1];j--;}
            samples[p][j]=row[p];
        }
        count++;
    }
    if(count!=ROUNDS){say(r,"Busy. Retry with the desktop and devices idle.\r\n");return;}
    say(r,active?"Core 0 APERF cycles":"Core 0 TSC ticks");
    say(r," | batches ");rnumber(r,count,10,1);
    say(r," | steps/batch ");rnumber(r,N,10,1);
    say(r," | raw min median max\r\n");
    for(unsigned p=0;p<PATHS;p++){
        say(r,names[p]);
        for(unsigned i=0;i<3;i++){
            say(r," ");rnumber(r,samples[p][i*(ROUNDS/2)],10,1);
        }
        say(r,"\r\n");
    }
}
