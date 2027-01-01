#include <assert.h>
#include <stdio.h>
#include "core/dma.h"

int main(void){
    EngineChannel a={0},b={0};
    Engine e={100,500};
    assert(!channel_busy(&a)&&!channel_ticket(&a));
    uint32_t seq=channel_begin(&a,300);
    assert(seq&&channel_post_n(&a,seq,31)&&channel_pending(&a)==32);
    assert(!channel_post_n(&a,seq,0)&&!channel_post_n(&a,seq,UINT32_MAX));
    assert(!channel_retire_n(&a,seq,33)&&!channel_retire_n(&a,seq,0));
    assert(channel_pending(&a)==32);
    assert(channel_enqueue(&b)&&channel_enqueue(&b)&&channel_pending(&b)==2);
    channel_due(&a,&e);channel_due(&b,&e);
    assert(e.delay==200&&!channel_expired(&a,299)&&channel_expired(&a,300));
    assert(!channel_expired(&b,UINT64_MAX));
    assert(channel_retire_n(&a,seq,30)&&channel_cancel(&a,seq));
    assert(!channel_arm(&a,350)&&a.end==300);
    assert(!channel_enqueue(&a)&&!channel_post(&a,seq)&&!channel_live(&a));
    assert(!channel_retire_n(&a,seq,2)&&!channel_pending(&a)&&channel_draining(&a));
    assert(!channel_begin(&a,400)&&channel_retire_n(&b,channel_ticket(&b),2));
    assert(!channel_busy(&b)&&channel_busy(&a));
    channel_quiesce(&a);
    uint32_t next=channel_begin(&a,channel_deadline(UINT64_MAX-4,5));
    assert(next&&next!=seq&&!channel_cancel(&a,seq)&&!channel_retire(&a,seq));
    e=(Engine){UINT64_MAX-4,2};
    channel_due(&a,&e);
    assert(e.delay==2&&!channel_expired(&a,0)&&channel_expired(&a,1));
    e.delay=100;channel_due(&a,&e);assert(e.delay==6);
    assert(channel_retire(&a,next)&&!channel_busy(&a));
    assert(!channel_arm(&a,100));
    assert(channel_begin(&b,0)&&channel_arm(&b,55)&&!channel_arm(&b,0)&&b.end==55);
    a.generation=UINT32_MAX;
    assert(channel_begin(&a,0)==1&&channel_post_n(&a,1,CHANNEL_DRAINING-2));
    assert(!channel_enqueue(&a)&&channel_live(&a));
    assert(channel_retire_n(&a,1,CHANNEL_DRAINING-1)&&!channel_busy(&a));
    puts("PASS DMA channel batch bounds, deadlines, independent drain, stale completion and wrap");
}
