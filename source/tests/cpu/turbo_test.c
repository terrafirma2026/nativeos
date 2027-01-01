// Exercise the actual boot policy with simulated CPUID and register access.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef struct {uint32_t a,b,c,d;} CpuId;
static int match=1,wrong_sku,blocked,unsupported;
static unsigned writes,reads,perf_writes,peak=31,hwp;
static unsigned generic,amd,vm,enable,cap,updates;
static uint64_t request,hwp_value;
static void write_perf_request(uint64_t desired){perf_writes++;if(!blocked)request=desired;}
static uint64_t value;
static CpuId cpu_leaf(unsigned leaf,unsigned sub){
    (void)sub;
    if(generic){
        if(!leaf)return amd?(CpuId){8,0x68747541,0x444d4163,0x69746e65}:
                            (CpuId){6,0x756e6547,0x6c65746e,0x49656e69};
        if(leaf==1)return (CpuId){.d=32,.c=vm<<31};
        if(leaf==0x80000000)return (CpuId){.a=0x80000008};
        if(leaf==0x80000008)return (CpuId){.b=unsupported?0:1<<27};
        if(leaf==6)return (CpuId){.a=unsupported?0:128};
        assert(0);
    }
    if(leaf==6)return (CpuId){.a=unsupported?0:(2|(hwp<<7))};
    if(leaf==0x16)return (CpuId){.b=3100};
    return (CpuId){.a=0x80000004,.c=128};
}
static int dell_skylake(CpuId vendor,CpuId cpu){(void)vendor;(void)cpu;return match;}
static void cpu_brand(uint8_t *brand){
    memset(brand,0,48);strcpy((char*)brand,wrong_sku?"Intel Core i5-6500TX":"Intel Core i5-6500T CPU");
}
static uint64_t cpu_counter(unsigned n){
    reads++;
    if(generic){
        if(n==(amd?0xc00102b1u:0x770))return enable;
        if(n==(amd?0xc00102b0u:0x771))return cap;
        assert(n==(amd?0xc00102b3u:0x774)&&enable);
        return hwp_value;
    }
    if(n==0x774)return hwp_value;
    if(n==0x199)return request;
    if(n==0x1ad)return peak;
    if(n==0x770)return hwp;
    assert(n==0x1a0);return value;
}
static void write_turbo_setting(uint64_t desired){writes++;if(!blocked)value=desired;}
static void performance_write(uint32_t reg,uint64_t val){
    if(reg==0x199){write_perf_request(val);return;}
    if(reg==0x1a0){write_turbo_setting(val);return;}
    updates++;
    if(reg==(amd?0xc00102b1u:0x770)){
        assert(val==1&&!enable);
        if(!blocked)enable=1;
        return;
    }
    assert(reg==(amd?0xc00102b3u:0x774));
    if(!blocked)hwp_value=val;
}
#define LAB_SPEED_TEST
#include "core/cpu/turbo.h"
static void portable_control(void){
    uint32_t state[4];
    generic=1;
    turbo_state=TURBO_SKIPPED;
    assert(frequency_parse("50%",3,3100)==1600&&frequency_parse("max",3,100)==100);
    assert(frequency_parse("50%",3,100)==50&&frequency_parse("3100",4,100)==UINT32_MAX);
    assert(frequency_parse("101%",4,100)==UINT32_MAX&&frequency_parse("0%",2,100)==UINT32_MAX);
    assert(frequency_parse("max",3,0)==UINT32_MAX);
    assert(frequency_mhz(800)&&frequency_mhz(3100)&&!frequency_mhz(850));
    assert(!frequency_mhz(700)&&!frequency_mhz(3200));
    for(amd=0;amd<2;amd++){
        enable=updates=reads=percent_target=0;
        unsigned kind=amd?PERF_AMD:PERF_INTEL;
        vm=1;assert(!performance_kind());vm=0;
        unsupported=1;assert(!performance_kind());unsupported=0;
        assert(performance_kind()==kind);
        performance_mode=kind;
        assert(lab_frequency(0,state)&&!state[0]&&!reads&&!updates);
        assert(!lab_frequency(101,state)&&!updates);
        cap=amd?0xc8804014:0x144080c8; // 20..200
        hwp_value=0x40081000000ULL;
        blocked=1;assert(!lab_frequency(50,state)&&!enable);blocked=0;
        assert(lab_frequency(50,state)&&state[0]==50&&state[2]==4&&state[3]==kind);
        assert(enable&&hwp_value==(amd?0x40081646464ULL:0x81646464ULL));
        assert(speed_request(kind,1,1)==1&&(hwp_value&0xffffff)==0x141414);
        assert(lab_frequency(100,state)&&(hwp_value&0xffffff)==0xc8c8c8);
        unsigned old=updates;
        assert(lab_frequency(0,state)&&state[0]==100&&updates==old);
        assert(lab_frequency(100,state)&&updates==old);
        cap=0;assert(!lab_frequency(50,state)&&updates==old);
        cap=amd?0x64804014:0x14408064;
        blocked=1;assert(!lab_frequency(50,state));blocked=0;
        assert(speed_request(kind,50,1)==50&&(hwp_value&0xffffff)==0x323232);
    }
    puts("PASS Intel HWP and AMD CPPC discovery, scaling, clamping, register preservation, denied writes and readback");
}
int main(void){
    value=0x4000850889ULL;
    assert(start_turbo(0)==TURBO_SKIPPED);
    match=0;assert(start_turbo(1)==TURBO_SKIPPED);match=1;
    wrong_sku=1;assert(start_turbo(1)==TURBO_SKIPPED);wrong_sku=0;
    assert(!writes&&!reads);
    assert(!speed_request(SPEED_NONE,31,1));
    assert(!speed_request(SPEED_MOCK,32,1));
    assert(speed_request(SPEED_MOCK,31,1)==31&&!reads);
    request=0x100000c00ULL;
    turbo_state=start_turbo(1);
    assert(turbo_state==TURBO_ENABLED&&value==0x850889&&writes==1);
    assert(request==0x1f00&&perf_writes==1&&perf_result==0x011f0c04);
    assert(start_turbo(1)==TURBO_ALREADY&&writes==1&&perf_writes==1&&perf_result==0x011f1f04);
    uint32_t state[4];
    assert(lab_frequency(0,state)&&state[0]==3100&&perf_writes==1);
    assert(!lab_frequency(3101,state)&&!lab_frequency(750,state)&&!lab_frequency(2050,state));
    assert(!lab_frequency(UINT32_MAX,state)&&perf_writes==1);
    turbo_state=TURBO_SKIPPED;assert(!lab_frequency(800,state));turbo_state=TURBO_ENABLED;
    hwp=1;assert(request_peak(cpu_leaf(1,0),value)==PERF_HWP);hwp=0;
    assert(request_peak(cpu_leaf(1,0),0)==PERF_NO_EIST);
    peak=28;assert(request_peak(cpu_leaf(1,0),value)==(PERF_LIMIT|(28<<8)));peak=31;
    assert(perf_writes==1);
    request|=0x500000005ULL;
    for(unsigned n=800;n<=3100;n+=100){
        assert(lab_frequency(n,state)&&state[0]==n);
        assert((request&~0xff00ULL)==(n==800?0x500000005ULL:0x400000005ULL));
    }
    assert(speed_request(SPEED_LEGACY,8,1)==8&&request==0x500000805ULL);
    assert(speed_request(SPEED_LEGACY,31,1)==31&&request==0x400001f05ULL);
    speed_caps=0x080c191f;
    hwp_value=0x40080000000ULL;
    for(unsigned n=800;n<=3100;n+=100){
        assert(lab_frequency(n,state)&&state[0]==n&&state[2]==4);
        assert(hwp_value==(0x80000000u|((n/100)*0x10101u)));
    }
    assert(!lab_frequency(3200,state));
    assert(speed_request(SPEED_HWP,9,1)==9&&hwp_value==0x80090909);
    blocked=1;
    assert(!speed_request(SPEED_LEGACY,8,1)&&!speed_request(SPEED_HWP,25,1));
    assert(!lab_frequency(1500,state));
    speed_caps=0;
    assert(!lab_frequency(1500,state));
    request=0xc00;
    assert(request_peak(cpu_leaf(1,0),value)==0x000c0c04);
    blocked=1;value=0x4000850889ULL;
    assert(start_turbo(1)==TURBO_MISMATCH);
    blocked=0;unsupported=1;
    assert(start_turbo(1)==TURBO_MISMATCH);
    portable_control();
    puts("PASS: Turbo targeting, change, idempotence and verification failures");
}
