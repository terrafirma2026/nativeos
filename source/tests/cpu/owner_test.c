// Single-step the production AP engine with in-memory doorbells. No EFI.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define WORKER_TEST
#include <stdint.h>
static uint64_t now;
static uint64_t ordered_time(void){return now;}
#include "core/cpu/worker.c"
#include "drivers/storage/nvme/reader.h"

static uint8_t page[4096] __attribute__((aligned(4096)));
static uint32_t dma[NV_PAIR_PAGES*1024] __attribute__((aligned(4096)));
static NvReader reader;
static uint32_t tail,head,status;
static uint32_t *word(unsigned at){return (uint32_t *)(page+at);}
static void fixture(void){
    memset(page,0,sizeof page);
    memset(dma,0,sizeof dma);
    memset(&reader,0,sizeof reader);
    status=1;
    const NvWorkerSetup hw={(uintptr_t)dma,5,3,8,&tail,&head,&status};
    now=19;tail=head=0;
    reader_bind(&reader,&hw,0x100000400ULL,64,1000000);
    assert(owner_bind(&reader.owner,(uint32_t *)page));
    *(uint64_t *)(page+JOB_CLOCK)=reader.rate;
}
static void issue(uint32_t n){
    reader.relative=4;reader.count=n;
    ++reader.owner.request;
    ++*word(AP_QUEUE_REQ);
    worker_step(page);
    assert(*word(AP_QUEUE_ACK)==*word(AP_QUEUE_REQ));
}
static void cqe(unsigned pos,unsigned cid,unsigned qid,unsigned status){
    uint32_t *entry=dma+1024+pos*4;
    entry[2]=qid<<16;
    entry[3]=(uint16_t)cid|(reader.phase<<16)|(status<<17);
}
static void irq(void){
    ++*word(AP_QUEUE_IRQ);
    worker_step(page);
}
int main(void){
    for(unsigned per=1;per<=4;per*=2){
        fixture();
        reader.hw.per_page=per;
        issue(3*per+1);
        assert(tail==4&&reader.pending==15);
        for(unsigned i=0;i<4;i++){
            const uint32_t *sq=dma+i*16;
            assert(sq[10]==1028+per*i&&sq[12]==(i==3?0:per-1));
            cqe(i,i+1,3,0);
        }
        irq();
        assert(!reader.pending&&head==4);
    }
    puts("PASS NVMe worker page splits for logical sectors from 1 to 4 KiB");
    fixture();
    *word(JOB_REQUEST)=JOB_PRNG;
    reader.cid=65533;
    issue(25);
    assert(tail==4&&reader.pending==15&&channel_live(&reader.lease));
    assert(reader.owner.alarm.due==reader.lease.end);
    for(unsigned i=0;i<4;i++){
        const uint32_t *sq=dma+i*16;
        assert(sq[0]==(2|((65534u+i)<<16))&&sq[1]==5);
        assert(sq[10]==1028+8*i&&sq[11]==1&&sq[12]==(i==3?0:7));
        uint64_t addr=(uint64_t)sq[7]<<32|sq[6];
        assert(addr==(uint64_t)(uintptr_t)reader_data(&reader)+i*4096);
    }
    // Partial and unrelated IRQs must not move a watchdog behind its peer.
    NativeTimer peer={0};
    TimerQueue *clock=reader.owner.clock;
    assert(queue_set(clock,now,reader.lease.end,&peer));
    cqe(0,0,3,0);cqe(1,65534,3,0);
    // A runnable compute job never causes speculative CQ polling.
    for(unsigned i=0;i<50;i++)assert(worker_step(page));
    assert(!head&&((Worker *)(page+JOB_REPLY))->samples==51*JOB_BATCH);
    irq();assert(head==2&&reader.pending==5&&!*word(AP_QUEUE_DONE));
    assert(reader.owner.alarm.due==reader.lease.end);
    irq();assert(head==2&&!reader.reads);
    assert(clock->head==&reader.owner.alarm&&reader.owner.alarm.next==&peer);
    assert(queue_cancel(clock,&peer));
    cqe(2,1,3,0);cqe(3,65535,3,0);irq();
    assert(head==4&&reader.reads==1&&*word(AP_QUEUE_DONE)==1&&reader.owner.result==IO_DONE);
    assert(!reader.owner.active&&!channel_busy(&reader.lease));
    assert(!((WorkerPrivate *)(page+JOB_PRIVATE))->queue.head);
    puts("PASS owner-local compute during DMA, coalescing, out-of-order tags and CID wrap");
    fixture();
    issue(8);cqe(0,1,3,0);
    now=reader.owner.alarm.due-1;worker_step(page);assert(!head);
    now++;worker_step(page);
    assert(reader.reads==1&&head==1&&*word(AP_QUEUE_DONE)==1);
    fixture();issue(8);
    now=reader.lease.end;worker_step(page);
    assert(reader.owner.result==IO_TIMEOUT&&reader.fault==2&&channel_draining(&reader.lease));
    cqe(0,1,3,0);irq();
    assert(head==1&&!reader.reads&&*word(AP_QUEUE_DONE)==1);
    assert(!channel_busy(&reader.lease)&&reader.fault==1&&reader.owner.result==IO_TIMEOUT);
    fixture();issue(8);now=reader.lease.end;worker_step(page);
    cqe(0,1,3,0);cqe(1,1,3,0);irq();
    assert(reader.fault==3&&!reader.reads&&*word(AP_QUEUE_DONE)==1);
    fixture();issue(8);cqe(0,1,3,0);cqe(1,2,3,0);irq();
    assert(reader.fault==2&&reader.owner.result==IO_FAILED&&!reader.reads&&channel_draining(&reader.lease));
    fixture();issue(8);now=reader.lease.end;worker_step(page);
    cqe(0,1,3,0);status=3;irq();
    assert(!head&&reader.fault==3&&channel_draining(&reader.lease));
    status=1;irq();
    assert(!head&&reader.fault==3&&channel_draining(&reader.lease));
    fixture();issue(8);now=reader.lease.end;worker_step(page);
    cqe(0,1,3,0);
    owner_publish(&reader.owner.review,1);
    ++*word(AP_QUEUE_REQ);
    worker_step(page);
    assert(head==1&&reader.fault==1&&!owner_busy(&reader.owner)&&!channel_busy(&reader.lease));
    assert(reader.owner.result==IO_TIMEOUT&&reader.owner.done==1&&!*word(AP_QUEUE_IRQ));
    puts("PASS surplus completion, CSTS guard and lost late interrupt retirement on owner");
    fixture();issue(8);cqe(0,1,3,0);now=reader.lease.end;worker_step(page);
    assert(reader.owner.result==IO_DONE&&reader.reads==1);
    puts("PASS lost IRQ recovery, boundary retirement, quarantine and late IRQ");
    for(unsigned i=0;i<3;i++){
        fixture();issue(16);
        cqe(0,1,3,0);cqe(1,i==0?1:2,i==1?4:3,i==2?1:0);irq();
        assert(reader.fault==(i==2?1:2)&&!reader.reads&&reader.owner.result==IO_FAILED);
        assert((i==2?!channel_busy(&reader.lease):channel_draining(&reader.lease)));
    }
    fixture();issue(0);assert(reader.fault&&!tail);
    fixture();issue(33);assert(reader.fault&&!tail);
    fixture();reader.sectors=5;issue(2);assert(reader.fault&&!tail);
    fixture();reader.owner.request=reader.owner.done=reader.owner.ticket=UINT32_MAX;
    *word(AP_QUEUE_DONE)=*word(AP_QUEUE_ACK)=*word(AP_QUEUE_REQ)=UINT32_MAX;
    issue(1);assert(tail==1&&*word(AP_QUEUE_DONE)==UINT32_MAX);
    cqe(0,1,3,0);irq();assert(!*word(AP_QUEUE_DONE)&&reader.reads==1);
    puts("PASS queue ownership, duplicate CQEs, failed command drain, bounds and ticket wrap");
}
