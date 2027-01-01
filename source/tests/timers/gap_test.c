#include "core/timers/gap.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    Gaps g;
    gap_reset(&g,2500000000ULL);
    for(int i=0;i<995;i++)add_gap(&g,i<500?62:68);
    uint64_t samples[]={2499,2500,25000,250000,250001};
    for(int i=0;i<5;i++)add_gap(&g,samples[i]);
    assert(g.count==1000 && g.worst==250001);
    assert(g.us1==4 && g.us10==3 && g.us100==2);
    assert(percentile(&g,50)==62 && percentile(&g,99)==68);
    assert(percentile(&g,100)==250001);
    add_gap(&g,UINT64_MAX);
    assert(g.count==1000&&g.worst==250001);
    assert(g.us1==4 && g.us10==3 && g.us100==2);
    // Non-integral ticks per microsecond on the Dell. Include the first
    // whole tick at each boundary, including the first missed period.
    gap_reset(&g,792139960);
    assert(!g.count&&!g.worst&&!g.us1&&!g.us10&&!g.us100);
    add_gap(&g,792);add_gap(&g,793);
    add_gap(&g,7921);add_gap(&g,7922);
    add_gap(&g,79213);add_gap(&g,79214);
    assert(g.us1==5&&g.us10==3&&g.us100==1);
    gap_reset(&g,TSC_MAX_HZ);
    assert(g.tick1==20000&&g.tick10==200000&&g.tick100==2000000);
    for(unsigned i=0;i<1000;i++)
        add_gap(&g,((uint64_t)((i*73)%1000))<<40);
    assert(percentile(&g,50)==(499ULL<<40));
    assert(percentile(&g,99)==(989ULL<<40));
    gap_reset(&g,1000000);
    add_gap(&g,0);add_gap(&g,UINT64_MAX);
    assert(!percentile(&g,50)&&percentile(&g,99)==UINT64_MAX);
    puts("PASS: jitter thresholds, exact full-width percentiles and sample bound");
}
