#include "core/memory/latency.h"
// CPUID leaf 4 enumerates data and unified caches independently of the
// benchmark sizes. Skip instruction caches and unknown leaves.
static void latency_geometry(Report *r){
    if(cpu_leaf(0,0).a<4)return;
    for(unsigned i=0;i<32;i++){
        CpuId c=cpu_leaf(4,i);
        unsigned kind=c.a&31;
        if(!kind)break;
        if(kind!=1&&kind!=3)continue;
        UINT64 size=((c.b&4095)+1ULL)*(((c.b>>12)&1023)+1)*
                    ((c.b>>22)+1)*(c.c+1ULL);
        SAY("L");DEC((c.a>>5)&7);SAY(kind==1?" data ":" unified ");
        DEC(size/1024);SAY(" KiB | line ");DEC((c.b&4095)+1);SAY(" B");ENDL();
    }
}
static void latency_ns(Report *r,UINT64 ps){
    DEC(ps/1000);SAY(".");rnumber(r,ps%1000,10,3);
}
// Other clients can claim pages during bench_yield. Measure only our release.
static int bench_release(UINT64 base,unsigned pages){
    UINT64 before=available;
    return pages_put(base)&&available-before==pages;
}
static int latency_report(Report *r){
    if(!policy.root||!hz||!cache_supported()){
        SAY("Latency needs verified WB memory, timer and 64-byte lines.");ENDL();return 0;
    }
    UINT64 base=pages_get(LATENCY_MAX_KIB/4,0);
    if(!base){SAY("No contiguous 32 MiB WB allocation available.");ENDL();return 0;}
    latency_geometry(r);
    SAY("Core 0 | dependent reads | 8 batch averages per size | 2048 loads/slice | TSC ");DEC(hz);SAY(" Hz");ENDL();
    SAY("KiB | loads/batch | min ns | median ns | max ns");ENDL();
    UINT64 start=ordered_time();
    int ok=1;
    for(unsigned kib=16;kib<=LATENCY_MAX_KIB;kib*=2){
        LoadTimes t;
        if(!latency_sample((LatencyLine *)(UINTN)base,kib,(UINT32)ticks(),&t)){ok=0;break;}
        DEC(kib);SAY(" | ");DEC(t.loads);SAY(" | ");latency_ns(r,t.low);
        SAY(" | ");latency_ns(r,t.median);SAY(" | ");latency_ns(r,t.high);ENDL();
    }
    for(unsigned off=0;off<LATENCY_MAX_KIB*1024;off+=65536){
        zero((UINT8 *)(UINTN)base+off,65536);
        bench_yield();
    }
    if(!bench_release(base,LATENCY_MAX_KIB/4)||!ok){
        SAY("Latency test incomplete. Discard results.");ENDL();return 0;
    }
    SAY("Temporary pages released | elapsed ms ");DEC((ordered_time()-start)/(hz/1000));ENDL();
    return 1;
}
