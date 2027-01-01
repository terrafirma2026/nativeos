// Boot performance policy and read-only measurements on the boot processor.
// See Intel SDM vol. 2 CPUID/RDTSC and vol. 4 Skylake MSRs.
#ifndef LAB_TELEMETRY_H
#define LAB_TELEMETRY_H
#include "core/timers/gap.h"
#include "../timers/ordered.h"
#include "active_clock.h"

#include "registers.h"
static ActiveClock active_sample(void){
    uint64_t m=cpu_counter(0xe7);
    return (ActiveClock){cpu_counter(0xe8),m};
}
static uint32_t reference_mhz(uint32_t nominal){
    return nominal?nominal:(uint32_t)((hz+500000)/1000000);
}
// CPUID, model and virtualization checks precede every path to RDMSR.
// No client-controlled register numbers. SSH measurements are read-only.
static int dell_skylake(CpuId vendor,CpuId cpu){
    return vendor.b==0x756e6547 && vendor.d==0x49656e69 && vendor.c==0x6c65746e &&
           cpu.a==0x506e3 && (cpu.d&(1u<<5)) && !(cpu.c&(1u<<31));
}
static void cpu_brand(uint8_t *brand){
    for(unsigned i=0;i<3;i++){
        CpuId b=cpu_leaf(0x80000002+i,0);
        const uint8_t *s=(const uint8_t*)&b;
        for(unsigned j=0;j<16;j++)brand[i*16+j]=s[j];
    }
}
static void performance_write(uint32_t reg,uint64_t desired){
    __asm__ volatile("wrmsr"::"c"(reg),"a"((uint32_t)desired),
                      "d"((uint32_t)(desired>>32)):"memory");
}
// The sole SSH command owns the scratch buffer, including on a timer wake.
#include "../timers/sample.h"
static struct {
    SampleWindow window;
    Gaps late,deadline;
    uint64_t armed;
    volatile uint64_t entered;
    unsigned direct,early,missing;
    uint32_t smi;
} timed_sample;
// Capability checks belong to the boot CPU. Sample only changing counters
// on subsequent turns, without serializing the desktop with CPUID.
static struct {
    CpuId vendor,cpu,power;
    int supported;
} monitor_cpu;
#include "turbo.h"
static uint32_t monitor_mhz;
static PackagePower package_power;
static void cpu_report(uint64_t *v,uint8_t *brand){
    CpuId vendor=monitor_cpu.vendor,cpu=monitor_cpu.cpu,power=monitor_cpu.power;
    uint32_t ext=cpu_leaf(0x80000000,0).a;
    if(ext>=0x80000004)cpu_brand(brand);
    v[9]=turbo_state;
    v[11]=perf_result;
    v[10]=(power.a>>1)&1;
    v[0]=cpu.a;v[1]=cpu.b>>24;
    v[2]=cpu_topology.cores;v[3]=cpu_topology.count;
    v[12]=1;
    for(unsigned k=1;k<cpu_topology.count;k++)v[12]+=worker_online(k);
    if(vendor.a>=0x16){
        CpuId freq=cpu_leaf(0x16,0);
        v[4]=freq.a&65535;v[5]=freq.b&65535;
    }
    v[6]=hz;
    v[7]=ext>=0x80000007 && (cpu_leaf(0x80000007,0).d&(1u<<8));
    if(power.c&1)v[8]=monitor_mhz;
}
// A connection can close while a measurement future is suspended.
void lab_sample_cancel(void){
    irq_scope.callback=0;
    irq_wait_mode=IRQ_IDLE;
    timer_cancel(&command_wake);
    command_wake.fire=NULL;
    command_wake.mode=TIMER_DEFERRED;
}
// Only one console command can own this scratch space. These two
// helpers also pair foreground timestamps during mixed I/O tests.
// Scheduling any wakeups is the caller's responsibility.
static inline void irq_measure_start(void){
    Gaps *g=&timed_sample.late;
    g->count=g->worst=0;
    irq_wait_mode=IRQ_MEASURE;
}
static void sample_stats(const Gaps *g,uint64_t out[4]){
    out[0]=g->count;out[1]=percentile(g,50);out[2]=percentile(g,99);out[3]=g->worst;
}
static inline void irq_measure_finish(uint64_t out[4]){
    irq_wait_mode=IRQ_IDLE;
    sample_stats(&timed_sample.late,out);
}
// Deadline timing is independent of IRQ attribution. Never subtract
// a stamp that arrived after callback entry or belongs to another IRQ.
static void sample_callback(NativeTimer *t,uint64_t late){
    uint64_t entered=ordered_time();
    (void)late;
    uint64_t seq=clock_irqs,stamp=irq_stamp,stamped=irq_sequence;
    store_gap(&timed_sample.deadline,entered-t->due);
    if(seq==timed_sample.armed)timed_sample.direct++;
    else if(seq!=stamped||tick_before(entered,stamp))timed_sample.missing++;
    else if(tick_before(stamp,t->due))timed_sample.early++;
    else store_gap(&timed_sample.late,entered-stamp);
}
// Take the timestamp here. The foreground records it after reclaiming the node.
static TIMER_IRQ_FN void direct_callback(NativeTimer *t,uint64_t late){
    (void)t;(void)late;
    timed_sample.entered=ordered_time();
    // A deadline caught later in the batch can postdate IRQ entry.
    timed_sample.armed=irq_stamp;
}
static int sample_pending(uint64_t now,unsigned mode){
    if(mode==8)timed_sample.armed=clock_irqs;
    timer_set(now,timed_sample.window.next,&command_wake);
    return -1;
}
// A negative result yields to the TCP executor. Zero means unavailable.
// The caller retains the result words across yields. Callback mode adds
// a second count, median, p99 and maximum at words 13..16.
int lab_sample(unsigned mode,uint64_t *v,int first){
    if(first){
        if(mode<2||(mode>4&&mode!=8&&mode!=10)||!(monitor_cpu.cpu.d&16)||hz<1000000||hz>TSC_MAX_HZ)return 0;
        if(mode==3&&(!monitor_cpu.supported||!(monitor_cpu.power.a&1)))return 0;
        // Both IRQ measurements reuse the jitter buffer.
        if(mode!=3){
            if(mode==8||mode==10){
                timed_sample.direct=timed_sample.early=timed_sample.missing=0;
                timed_sample.deadline.count=timed_sample.deadline.worst=0;
                timed_sample.late.count=timed_sample.late.worst=0;
                command_wake.mode=mode==10?TIMER_DIRECT:TIMER_DEFERRED;
                command_wake.fire=mode==10?direct_callback:sample_callback;
                irq_scope.callback=1;
            }else if(mode==4)irq_measure_start();
            else gap_reset(&timed_sample.late,hz);
            if(monitor_cpu.supported)timed_sample.smi=cpu_counter(0x34);
        }
        timed_sample.window=sample_window(ordered_time(),hz,mode==3?100:GAP_SAMPLES);
        return sample_pending(timed_sample.window.start,mode);
    }
    if(command_wake.fire&&command_wake.queue)return -1;
    SampleWindow *w=&timed_sample.window;
    uint64_t now=ordered_time(),late;
    if(!w->left)return 0;
    if(!sample_take(w,now,&late))return -1; // Earlier IRQ, same wake remains armed.
    if(mode==10){
        uint64_t delta=timed_sample.entered-command_wake.due;
        store_gap(&timed_sample.deadline,delta);
        if(!command_wake.delivered)timed_sample.direct++;
        else if(tick_before(timed_sample.armed,command_wake.due))timed_sample.early++;
        else store_gap(&timed_sample.late,timed_sample.entered-timed_sample.armed);
    }
    if(mode==2)add_gap(&timed_sample.late,late);
    else if(mode==3){
        uint32_t reasons=cpu_counter(0x64f),status=cpu_counter(0x19c);
        v[0]+=reasons&1;
        v[1]+=(status>>2)&1;
        v[2]+=(reasons>>1)&1;
        v[3]+=(reasons>>10)&1;
        v[4]+=(reasons>>11)&1;
        v[5]+=(reasons>>6)&1;
        v[6]+=(reasons>>7)&1;
        v[7]|=reasons&0xffff;
        v[8]=reasons>>16;v[9]=status&0xffff;
    }
    if(w->left)return sample_pending(now,mode);
    lab_sample_cancel();
    v[12]=(now-w->start)*1000000/hz;
    if(mode!=3){
        Gaps *g=&timed_sample.late;
        v[9]=monitor_cpu.supported;
        if(monitor_cpu.supported)v[10]=(uint32_t)(cpu_counter(0x34)-timed_sample.smi);
        v[0]=hz;v[1]=now-w->start;
        irq_measure_finish(v+2);
        if(mode==2){v[6]=g->us1;v[7]=g->us10;v[8]=g->us100;}
        if(mode==8||mode==10){
            v[1]=w->count;v[6]=timed_sample.direct;
            v[7]=timed_sample.early;v[8]=timed_sample.missing;
            sample_stats(&timed_sample.deadline,v+13);
        }
        v[11]=GAP_SAMPLES-w->count;
    }else{
        v[10]=monitor_mhz;
        v[11]=(cpu_counter(0xce)>>8)&255;
    }
    return w->count;
}
// Package telemetry is optional. The dashboard only needs core 0.
static int cpu_temperature(uint64_t *v,int package){
    if(!monitor_cpu.supported||!(monitor_cpu.power.a&1))return 0;
    v[0]=(cpu_counter(0x1a2)>>16)&255;
    v[1]=(uint32_t)cpu_counter(0x19c);
    if(package&&(monitor_cpu.power.a&(1u<<6)))v[2]=(uint32_t)cpu_counter(0x1b1);
    return v[0]&&v[0]<=127;
}
int lab_telemetry(unsigned mode,uint64_t *v,uint8_t *brand){
    if(mode)return mode==1&&cpu_temperature(v,1);
    cpu_report(v,brand);
    return 1;
}
// The desktop consumes the same validated samples as the console.
// Start before worker setup so the first sample includes real startup work.
static ActiveClock previous_clock;
static uint32_t clock_ref;
static void cpu_monitor_start(void){
    CpuId vendor=cpu_leaf(0,0);
    monitor_cpu.vendor=vendor;
    monitor_cpu.cpu=cpu_leaf(1,0);
    monitor_cpu.power=vendor.a>=6?cpu_leaf(6,0):(CpuId){0};
    monitor_cpu.supported=dell_skylake(vendor,monitor_cpu.cpu);
    clock_ref=0;
    if(monitor_cpu.supported)package_power=(PackagePower){.energy=(uint32_t)cpu_counter(0x611),
        .shift=(cpu_counter(0x606)>>8)&31,.time=ticks()};
    if((monitor_cpu.power.c&1)&&(monitor_cpu.supported||performance_kind())){
        clock_ref=reference_mhz(vendor.a>=0x16?cpu_leaf(0x16,0).a&65535:0);
        previous_clock=active_sample();
    }
}
static void cpu_monitor_sample(uint32_t *mhz,uint32_t *temperature){
    if(package_power.time)
        power_sample(&package_power,(uint32_t)cpu_counter(0x611),ticks(),hz);
    if(clock_ref){
        ActiveClock now=active_sample();
        *mhz=monitor_mhz=active_mhz(previous_clock,now,clock_ref);
        previous_clock=now;
    }
    uint64_t v[2];
    *temperature=0;
    if(cpu_temperature(v,0)&&(v[1]&(1u<<31))){
        unsigned margin=(v[1]>>16)&127;
        if(margin<v[0])*temperature=v[0]-margin;
    }
}
#endif
