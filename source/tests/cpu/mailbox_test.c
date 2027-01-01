// Mock only the APIC boundary. IRQ delivery and HLT run in the four-CPU VM.
#include <assert.h>
#include <stdio.h>
#include "core/cpu/worker.h"
static uint32_t pages[3][4096/4];
static volatile uint32_t *speed_pages[3]={pages[0],pages[1],pages[2]};
static unsigned speed_sequence,probes,wakes,barriers;
enum {worker_count=3};
static const struct {unsigned count;} cpu_topology={4};
static unsigned offline;
static int workers_complete(void){return !offline;}
static unsigned performance_mode;
static int busy;
static uint32_t expected;
static int speed_icr_idle(void){probes++;return !busy;}
static void fence(void){barriers++;}
static void speed_deliver(uint32_t dest,uint32_t vector);
#include "core/cpu/mailbox.h"
static void speed_deliver(uint32_t dest,uint32_t vector){
    assert(!busy);
    if(vector==VECTOR_WORKER){
        assert(dest==7&&pages[1][JOB_REQUEST/4]==expected);
        assert(!pages[0][JOB_REQUEST/4]&&!pages[2][JOB_REQUEST/4]);
    }else{
        assert(!dest&&vector==((3u<<18)|VECTOR_WORKER));
        for(unsigned i=0;i<3;i++)assert(pages[i][AP_SPEED/4]==expected);
    }
    wakes++;
}
int main(void){
    for(unsigned i=0;i<3;i++){
        pages[i][AP_ACK/4]=31;
        pages[i][AP_ID/4]=pages[i][AP_EXPECTED_ID/4]=6+i;
    }
    assert(speed_post(31)&&speed_sequence==1);
    assert(worker_post(pages[1],JOB_REQUEST,257));
    assert(!probes&&!wakes&&barriers==2);
    pages[1][AP_HINT/4]=UINT32_MAX;
    busy=1;
    assert(!worker_post(pages[1],JOB_REQUEST,516)&&pages[1][JOB_REQUEST/4]==257);
    assert(!speed_post(8)&&speed_sequence==1);
    for(unsigned i=0;i<3;i++)assert(pages[i][AP_SPEED/4]==287);
    assert(probes==2&&!wakes);
    busy=0;
    expected=516;
    assert(worker_post(pages[1],JOB_REQUEST,expected)&&wakes==1);
    expected=520;
    assert(speed_post(8)&&speed_sequence==2&&wakes==2);
    assert(probes==4&&barriers==2);
    assert(!speed_post(32)&&!speed_post(7));
    offline=2;
    assert(!speed_post(10)&&probes==4&&wakes==2);
    offline=0;
    pages[2][AP_ID/4]=0;
    assert(!speed_post(10)&&probes==4&&wakes==2);
    puts("PASS monitored stores, busy ICR retry, targeted worker IPI and shared speed wake");
}
