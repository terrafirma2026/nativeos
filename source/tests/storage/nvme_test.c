// Isolated controller, fake CQ and MMIO. No device, sleeps or EFI calls.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <efi.h>
#include <efilib.h>
#include "core/engine.h"
#include "core/timers/tsc.h"
#include "core/io.h"
static UINT64 nv_irqs,idle_waits;
static void fence(void){__asm__ volatile("mfence":::"memory");}
static void cp(UINT8 *d,const UINT8 *s,UINTN n){memcpy(d,s,n);}
static void zero(UINT8 *p,UINTN n){memset(p,0,n);}
static int cache_dma(const void *p,UINT64 n,int strict){return !strict&&p&&n;}
static int cache_mmio(UINT64 p,UINT64 n){return p&&n;}
static void nv_prepare_irq(void){}
static void nvme_events(void){}
#include "drivers/storage/nvme/storage.h"

static unsigned parks;
static int reject(IoRequest *r){
    assert(r->step==nv_client_step||r->step==nv_step);
    ++parks;
    return IO_FAILED;
}
static void fixture(void){
    static _Alignas(4096) StoragePages pages;
    static UINT32 bar[0x1100/4];
    memset(&nv,0,sizeof nv);
    memset(&pages,0,sizeof pages);
    memset(bar,0,sizeof bar);
    nv_io=nv_peer=(NvGroup){0};
    nv.dma=&pages;nv.mmio=(UINTN)bar;nv.stride=4;nv.stage=20;
    nv.ns=7;nv.vol.disk.bytes=512;nv.vol.disk.blocks=1024;nv.vol.disk.count=128;
    nv.cursor[1].phase=1;lab_enabled=esp_enabled=1;
    reg_set(0x1c,1);
    io_park=reject;parks=io_again=0;hz=1000000;
    assert(nv_power_idle());
}
static void post(unsigned offset,UINT16 cid){
    Cursor *c=&nv.cursor[1];
    unsigned at=c->head+offset;
    volatile UINT32 *entry=nv.dma->q[1].cq[at%QDEPTH];
    entry[2]=1<<16;
    entry[3]=cid|((c->phase^(at>=QDEPTH))<<16);
}
static void rejected_write(void){
    fixture();
    UINT8 src[9*512]={0x31};
    assert(!lab_blocks(1,0,9,src)&&parks==1);
    assert(nv.err&&nv.late&&channel_draining(&nv_io.lease));
    assert(nv.dma->q[1].sq[0][12]==((1u<<30)|7)&&reg_get(0x1008)==1);
    assert(!nv_power_idle()&&!nv_power_idle()&&parks==1);
    src[0]=0x78;
    assert(!esp_blocks(1,0,1,src)&&nv.dma->data[0]==0x31);
    post(0,nv_io.cid);
    NvWait waiter={0};
    nv.first=&waiter;
    assert(!nv_power_idle()&&!reg_get(0x100c));
    nv.first=NULL;nv.reserved=3;
    assert(!nv_power_idle()&&!reg_get(0x100c));
    nv.reserved=0;
    assert(nv_power_idle()&&nv_queue_idle()&&reg_get(0x100c)==1);
    assert(nv.err&&!lab_blocks(1,1,1,src)&&!esp_blocks(0,0,1,src));
    assert(!nv_begin(READ_SECTOR,0,1,NULL)&&reg_get(0x1008)==1&&parks==1);
    fixture();
    assert(!execute_nv(READ_SECTOR,1)&&parks==1&&!nv_power_idle());
    post(0,nv_io.cid);
    assert(nv_power_idle()&&nv.err&&nv_queue_idle());
    puts("PASS refused NVMe park, FUA barrier, late shutdown retirement without retry");
}
static void routed_completion(void){
    fixture();
    nv_irq_mode=1;
    NvWait a={.mask=1},b={.mask=2};
    a.id=nv_begin_group(&nv_io,LAB_READ,0,8,NULL);
    b.id=nv_begin_group(&nv_peer,LAB_READ,8,8,NULL);
    IoWork first={0},second={0};
    assert(a.id&&b.id&&io_submit(&first,nv_client_step,&a,&a)&&
           io_submit(&second,nv_client_step,&b,&b));
    UINT64 now=nv_io.lease.end-100;
    io_advance(&(Engine){now,100});
    assert(!io_work&&io_slots[WAKE_DISK]==&first&&io_slots[WAKE_PEER]==&second);
    post(0,nv_peer.cid);
    io_advance(&(Engine){now+1,100});
    assert(!second.result&&nv_peer.pending);
    nv_irqs++;io_post(WAKE_STORAGE);
    io_advance(&(Engine){now+2,100});
    assert(second.result==IO_DONE&&!first.result&&!io_slots[WAKE_PEER]);
    io_advance(&(Engine){now+3,100});
    assert(io_slots[WAKE_DISK]==&first);
    post(0,nv_io.cid);
    io_advance(&(Engine){nv_io.lease.end,100});
    assert(first.result==IO_DONE&&!io_live()&&!io_slots[WAKE_DISK]&&nv_queue_idle());
    nv_irq_mode=0;
    puts("PASS NVMe shared IRQ, out-of-order peer and deadline completion");
}
static void shared_timeout(void){
    fixture();
    nv.cursor[1].head=QDEPTH-1;
    nv.dma->q[1].cq[0][3]=nv.dma->q[1].cq[1][3]=nv.dma->q[1].cq[2][3]=1<<16;
    UINT32 a=nv_begin_group(&nv_io,LAB_READ,0,16,NULL);
    UINT32 b=nv_begin_group(&nv_peer,LAB_READ,16,8,NULL);
    assert(a&&b&&!nv_power_idle());
    nv_quarantine(&nv_io,a+1,1);
    assert(!nv.err&&channel_active(&nv_io.lease,a)&&channel_active(&nv_peer.lease,b));
    Engine e={nv_io.lease.end,hz};
    assert(nv_poll(&nv_io,a,&e)==IO_TIMEOUT&&io_again);
    assert(nv_poll(&nv_peer,b,&e)==IO_FAILED&&channel_draining(&nv_peer.lease));
    post(0,nv_peer.cid);
    assert(!nv_power_idle()&&!nv.cursor[1].head&&nv_io.pending==3&&!nv_peer.pending);
    assert(!nv_power_idle()&&channel_draining(&nv_peer.lease));
    post(0,nv_io.cid);post(1,nv_io.cid-1);
    assert(nv_power_idle()&&nv_queue_idle()&&nv.err&&reg_get(0x100c)==2);
    assert(!parks&&reg_get(0x1008)==3&&!nv_begin(LAB_READ,0,1,NULL));
    puts("PASS shared NVMe timeout wakes both clients, partial CQ retirement across phase wrap");
}
static void unsafe_queue(void){
    for(unsigned fault=0;fault<10;fault++){
        fixture();
        UINT32 id=nv_begin(LAB_READ,0,8,NULL);
        Engine e={nv_io.lease.end,hz};
        if(fault==0)reg_set(0x1c,3);
        assert(nv_step(&id,&e)==(fault?IO_TIMEOUT:IO_FAILED));
        reg_set(0x1c,1);
        post(0,nv_io.cid);
        switch(fault){
        case 1: reg_set(0x1c,~0u);break;
        case 2: reg_set(0x1c,3);break;
        case 3: reg_set(0x1c,0);break;
        case 4: post(0,nv_io.cid+1);break;
        case 5: nv.dma->q[1].cq[0][2]=0;break;
        case 6: post(1,nv_io.cid);break;
        case 7: nv.dma->q[1].cq[0][2]|=QDEPTH;break;
        case 8: reg_set(0x1c,0x11);break;
        case 9: nv.stage=13;break;
        }
        assert(!nv_power_idle()&&nv.err&&!nv.late);
        reg_set(0x1c,1);
        assert(!nv_power_idle()&&channel_draining(&nv_io.lease));
        assert(!nv_begin(LAB_READ,0,1,NULL)&&reg_get(0x1008)==1&&!parks);
    }
    puts("PASS missing, failed, malformed and surplus NVMe completions keep DMA quarantined");
}
static void error_wake(void){
    fixture();
    UINT32 id=nv_begin(LAB_READ,0,16,NULL);
    NvWait waiter={0};
    nv.first=&waiter;
    post(0,nv_io.cid);
    nv.dma->q[1].cq[0][3]|=7u<<17;
    Engine e={nv_io.lease.end-1,hz};
    assert(nv_step(&id,&e)==IO_PENDING&&io_again&&nv.err==7);
    assert(nv_admit(&waiter)==IO_FAILED&&!waiter.mask&&!nv_power_idle());
    nv.first=NULL;
    post(0,nv_io.cid-1);
    assert(nv_step(&id,&e)==IO_FAILED&&nv_power_idle()&&!nv.late&&!parks);
    puts("PASS failed NVMe read wakes queued writers before sibling completion");
}
static void admission_wake(void){
    fixture();
    NvWait held={.shared=1},writer={0},reader={.shared=1};
    assert(nv_admit(&held)==IO_DONE);
    nv.first=&writer;writer.next=nv.last=&reader;reader.prev=&writer;
    ProbeWait a={nv_admit,&writer,500,&writer.wake},b={nv_admit,&reader,500,&reader.wake};
    IoWork x={0},y={0};
    assert(io_submit(&x,probe_step,&a,&writer)&&io_submit(&y,probe_step,&b,&reader));
    io_advance(&(Engine){1,1000});
    assert(!io_work&&writer.wake==&x&&reader.wake==&y);
    nv_release(&held,1);
    assert(io_work==&x&&reader.wake==&y);
    io_advance(&(Engine){2,1000});
    assert(x.result==IO_DONE&&nv.reserved==NV_EXCLUSIVE&&reader.wake==&y);
    nv.first=&reader;reader.prev=NULL;
    nv_release(&writer,1);
    io_advance(&(Engine){3,1000});
    assert(y.result==IO_DONE&&!reader.wake&&!io_live());
    nv.first=nv.last=NULL;
    nv_release(&reader,1);
    puts("PASS reservation wakes the writer first and keeps the later reader parked");
}
static void reader_fairness(void){
    fixture();
    NvWait slow={.core=1,.shared=1},queued=slow,peer={.core=2,.shared=1};
    NvWait writer={0},boot={.shared=1},other={.core=3,.shared=1};
    assert(nv_admit(&slow)==IO_DONE);
    nv.first=nv.last=&queued;
    assert(nv_admit(&queued)==IO_PENDING&&nv_admit(&slow)==IO_PENDING);
    assert(nv_admit(&peer)==IO_DONE&&nv_admit(&boot)==IO_DONE);
    queued.next=nv.last=&writer;
    assert(nv_admit(&other)==IO_PENDING&&nv_admit(&writer)==IO_PENDING);
    nv.reserved=0;
    assert(nv_admit(&writer)==IO_PENDING&&nv_admit(&queued)==IO_DONE);
    nv.first=&writer;
    assert(nv_admit(&other)==IO_PENDING&&nv_admit(&writer)==IO_PENDING);
    nv.reserved=0;
    assert(nv_admit(&writer)==IO_DONE&&nv.reserved==NV_EXCLUSIVE);
    puts("PASS blocked NVMe reader isolates its queue while waiting writes fence all readers");
}
int main(void){
    fixture();
    assert(storage_profile()==STORAGE_REFERENCE&&nv.stage==20&&nv.ns==7&&storage_nvme());
    UINT32 id=nv_begin(LAB_READ,0,1,NULL);
    post(0,nv_io.cid);post(1,nv_io.cid+1);
    Engine turn={ticks(),hz};
    assert(nv_step(&id,&turn)==IO_FAILED&&channel_draining(&nv_io.lease));
    assert(!nv_power_idle()&&!nv_begin(LAB_READ,0,1,NULL));
    admission_wake();
    reader_fairness();
    rejected_write();
    routed_completion();
    shared_timeout();
    unsafe_queue();
    error_wake();
}
