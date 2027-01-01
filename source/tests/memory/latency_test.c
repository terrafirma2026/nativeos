#include <stdio.h>
#include <assert.h>
#include <stdint.h>
#include "native.c"
#include "core/memory/copy.h"

static int corrupt;
void *copy_sse2(void *d,const void *s,UINTN n){
    copy_forward(d,s,n);
    if(corrupt)((UINT8 *)d)[n-1]^=1;
    return d;
}
void *__wrap_memcpy(void *d,const void *s,UINTN n){return copy_avx(d,s,n);}

enum { N=LATENCY_MAX_KIB*(1024/CACHE_LINE) };
static LatencyLine lines[N] __attribute__((aligned(CACHE_LINE)));
static uint8_t seen[N];
static unsigned turns;
static void observe(void){turns++;}
int main(void){
    assert(latency_ps(16384,16384,800000000)==1250);
    assert(latency_ps(131072,32768,2500000000ULL)==1600);
    for(unsigned kib=16;kib<=LATENCY_MAX_KIB;kib*=2){
        unsigned n=kib*1024/CACHE_LINE;
        latency_link(lines,n,12345);
        LatencyLine *p=lines;
        zero(seen,n);
        for(unsigned i=0;i<n;i++){
            assert(p>=lines&&p<lines+n&&!seen[p-lines]);
            seen[p-lines]=1;
            p=p->next;
        }
        assert(p==lines&&latency_walk(lines,n)==lines);
    }
    LoadTimes t;
    assert(!latency_sample(lines,16,1,&t));
    hz=2500000000ULL;
    assert(!latency_sample(lines,0,1,&t)&&!latency_sample(lines,48,1,&t));
    assert(!latency_sample(lines,65536,1,&t));
    bench_turn=observe;
    assert(latency_sample(lines,128,1,&t)&&t.loads==16384);
    assert(turns==1+LATENCY_BATCHES*(t.loads/WALK_SLICE));
    assert(t.low&&t.low<=t.median&&t.median<=t.high);
    // A failed allocation must not consume any pages or return timings.
    unsigned char buf[128];
    Report r={buf,0,sizeof(buf)};
    policy.root=1;
    assert(!latency_report(&r)&&!available&&r.n);
    static uint8_t pool[10*4096] __attribute__((aligned(4096)));
    assert(pages_add((uintptr_t)pool,10));
    uint64_t base=pages_get(9,0),other=pages_get(1,0);
    assert(base&&other&&!available);
    assert(bench_release(base,9)&&available==9);
    assert(!bench_release(base,9)&&!bench_release(other,2)&&available==10);
    if(__builtin_cpu_supports("avx"))boot_simd.verified=SIMD_AVX;
    turns=r.n=0;
    assert(copy_report(&r)&&available==10);
    // 16 slices per trial, except 1500-byte copies which need 17.
    assert(turns==65*5*(boot_simd.verified?3:2));
    corrupt=1;r.n=0;
    assert(!copy_report(&r)&&available==10);
    puts("PASS full-size RAM copy trials, slice count, mismatch and release");
    puts("PASS latency cycle coverage, dependent loads, timer scaling, sizes and allocation failure");
}
