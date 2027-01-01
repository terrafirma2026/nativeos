#include <assert.h>
#include <stdio.h>
#include "core/cpu/worker.h"
static uint32_t pages[3][4096/4];
static volatile uint32_t *speed_pages[3]={pages[0],pages[1],pages[2]};
static unsigned speed_sequence;
enum {worker_count=3};
static const struct {unsigned count;} cpu_topology={4};
static unsigned offline;
static int workers_complete(void){return !offline;}
static unsigned performance_mode;
#include "core/cpu/mailbox.h"
int main(void){
    for(unsigned i=0;i<3;i++){
        pages[i][AP_ACK/4]=31;
        pages[i][AP_ID/4]=pages[i][AP_EXPECTED_ID/4]=6+i;
    }
    assert(speed_post(31)&&speed_sequence==1);
    worker_publish(pages[1],JOB_REQUEST,257);
    assert(pages[1][JOB_REQUEST/4]==257&&!pages[0][JOB_REQUEST/4]&&!pages[2][JOB_REQUEST/4]);
    for(unsigned i=0;i<3;i++)assert(pages[i][AP_SPEED/4]==287);
    assert(speed_post(8)&&speed_sequence==2);
    for(unsigned i=0;i<3;i++)assert(pages[i][AP_SPEED/4]==520);
    assert(!speed_post(32)&&!speed_post(7));
    offline=2;
    assert(!speed_post(10)&&speed_sequence==2);
    offline=0;
    pages[2][AP_ID/4]=0;
    assert(!speed_post(10)&&speed_sequence==2);
    for(unsigned i=0;i<3;i++)assert(pages[i][AP_SPEED/4]==520);
    puts("PASS targeted release stores and all-worker frequency validation");
}
