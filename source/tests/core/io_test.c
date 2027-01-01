// Simulate two independent controllers without real MMIO or timed sleeps.
#include <assert.h>
#include <stdio.h>
#include "native.c"
int ws_idle(void){assert(!"Unexpected workspace call");return 0;}
static XTrb rings[2][256];
static UINT32 regs[2][8];
static UINT64 step(void *ctx){
    unsigned *called=ctx;
    (*called)++;
    Engine e={0};
    engine_progress(&e,NULL,0); // reentry cannot steal either completion
    return 1000;
}
// Advance directly to the deadline. No hardware interrupt or delay required.
static unsigned parks;
static int at_deadline(IoRequest *r){
    if(r->step==xirq_step){
        XCompletion *c=r->ctx;
        parks++;
        return io_resume(r,&(Engine){c->ring->channel.end,r->cap});
    }
    assert(r->step==probe_step);
    ProbeWait *w=r->ctx;
    Engine e={w->end,r->cap};
    ++parks;
    if(w->probe==register_probe&&r->owner){
        RegisterCheck *reg=w->ctx;
        assert(r->owner==reg->ptr);
        *(volatile UINT32 *)reg->ptr=0x80001234u;
    }
    return r->step(r->ctx,&e);
}
static int second_probe(void *ctx){
    return ++*(unsigned *)ctx==2;
}
static unsigned slices;
static void count_slice(void *owner){
    assert(owner==&nv);
    slices++;
}
static void idle_deadlines(void){
    assert(device_delay(100,90,0)==90);
    wifi.scanning=1;wifi.next=150;
    assert(device_delay(100,90,0)==50);
    repeat_due=120;
    assert(device_delay(100,90,0)==20);
    hd.stopping=1;
    assert(!device_delay(100,90,0));
    hd.stopping=0;
    power_pending=1;power_deadline=110;
    assert(device_delay(100,90,0)==10);
    repeat_due=power_pending=power_deadline=0;
    wifi.scanning=0;wifi.next=0;
    IoWork job={.due=130};
    io_sleep=io_last=&job;
    assert(device_delay(100,90,0)==30);
    io_sleep=io_last=NULL;
    puts("PASS idle decision preserves competing USB, audio, radio, power and I/O deadlines");
}
static void probe_paths(void){
    assert(!desk.pending&&!desktop_runnable());
    desktop_key(HID_A,0);
    assert(!engine_delay(100,0,0));
    desktop_job.run=probe_paths;
    assert(desktop_runnable());
    desk.action=ACTION_HELD;
    assert(!desktop_runnable());
    desktop_job.run=NULL;
    assert(desktop_runnable());
    desk.action=ACTION_READY;
    // Input waits for link training. Its timer can fire at the end of
    // dispatch, after the last chance to advance the display this turn.
    trial.timer.fire=mode_wake;
    assert(timer_set(100,150,&trial.timer));
    trial.phase=MODE_SET;
    assert(engine_delay(100,0,0)==50);
    trial.phase=MODE_UNDO;
    assert(engine_delay(100,0,0)==50);
    desk.tail=desk.action=0;
    assert(timer_dispatch(150)&&trial.due);
    assert(!engine_delay(150,0,0));
    trial.phase=MODE_IDLE;
    trial.due=0;
    desktop_request(1);
    assert(!engine_delay(150,0,0));
    desk.requested=desk.action=0;
    desk.showing=desk.dirty=gpu.pending=1;
    assert(engine_delay(150,0,0)>0);
    gpu.pending=0;
    assert(!engine_delay(150,0,0));
    desk.showing=desk.dirty=0;
    puts("PASS desktop input, display timer handoff and deferred redraw after a page flip");
    UINT64 saved_rate=hz;
    hz=1000000000;
    UINT64 start=UINT64_MAX-2000000000,renew=renewal_tick(start,11);
    assert(renew-start==5000000000&&tick_before(start,renew)&&!tick_before(renew,renew));
    hz=TSC_MAX_HZ;
    assert(renewal_tick(start,UINT32_MAX)-start==INT64_MAX);
    hz=saved_rate;
    puts("PASS shared DHCP wake across TSC wrap and long lease saturation");
    io_checkpoint=count_slice;
    for(unsigned i=1;i<=32;i++){
        io_batch(&nv,i);
        assert(slices==i/8);
    }
    io_checkpoint=NULL;
    puts("PASS consecutive ready storage requests service one turn per eight tags");
    volatile UINT32 word=6;
    volatile UINT8 byte=0xff;
    io_park=at_deadline;
    assert(io_register(&word,4,3,2,100,10));
    assert(io_register(&byte,1,0xff,0xff,100,10));
    word=~0u;
    assert(!io_register(&word,4,3,3,100,10)&&!parks);
    word=0;
    assert(!io_register(&word,4,3,2,100,10)&&parks==1);
    unsigned calls=0;
    assert(io_probe(second_probe,&calls,NULL,100,10)==IO_DONE&&calls==2&&parks==2);
    IoWork claim={0};
    assert(io_submit(&claim,delay_step,&saved_rate,&nv));
    assert(io_probe(second_probe,&calls,&nv,100,10)==IO_FAILED&&calls==2&&parks==2);
    assert(io_await(delay_step,NULL,&nv)==IO_FAILED);
    assert(io_work==&claim&&claim.result==IO_PENDING);
    io_advance(&(Engine){saved_rate,100});
    assert(!io_work&&claim.result==IO_DONE);
    puts("PASS conflicting foreground probe rejected before consuming a queued completion");
    RegisterCheck phy={&word,1u<<31,1u<<31,4,0};
    assert(register_match(&phy,(void *)&word,100,10)&&phy.value==0x80001234u&&parks==3);
    io_park=NULL;
    puts("PASS ready and absent registers skip parking, boundary completion wins");
}
static void usb_backlog(XHost *hc){
    // A matching event leaves 33 coalesced descriptors and no further IRQ.
    unsigned first=hc->head;
    for(unsigned i=first;i<first+34;i++)hc->events[i][3]=(32u<<10)|hc->cycle;
    hc->events[first][0]=0x4560;
    hc->events[first][2]=(1u<<24)|7;
    unsigned left=0;
    XSlot slot={.host=hc,.slot=1,.rx={.ep=3}},*slots[]={&slot};
    hc->slots_used=slots;hc->used=1;
    assert(channel_begin(&slot.rx.channel,0));
    hc->events[first][3]|=(1u<<24)|(3u<<16);
    XCompletion c=xcompletion(hc,&slot.rx,0x4560,&left);
    slot.rx.wait=&c;
    hc->due=usb_more=0;
    assert(xdrain(hc,&c,X_BATCH)==IO_DONE&&left==7&&hc->head==first+1&&usb_more&&hc->backlog&&!hc->due);
    c.target=0;
    hc->due=usb_more=0;
    assert(xdrain(hc,&c,X_BATCH)==IO_PENDING&&hc->head==first+33&&usb_more&&hc->backlog&&!hc->due);
    hc->due=usb_more=0;
    assert(xdrain(hc,&c,X_BATCH)==IO_PENDING&&hc->head==first+34&&!usb_more&&!hc->backlog&&!hc->due);
    // At the deadline a second batch is already in memory. No further IRQ.
    first=hc->head;
    for(unsigned i=first;i<=first+X_BATCH;i++)hc->events[i][3]=(32u<<10)|hc->cycle;
    hc->events[first+X_BATCH][0]=0x4780;
    hc->events[first+X_BATCH][2]=(1u<<24)|9;
    hc->events[first+X_BATCH][3]|=(1u<<24)|(3u<<16);
    assert(channel_begin(&slot.rx.channel,42));
    c=xcompletion(hc,&slot.rx,0x4780,&left);
    assert(xirq_step(&c,&(Engine){42,1})==IO_DONE&&left==9&&!hc->backlog);
    hc->slots_used=NULL;hc->used=0;
    puts("PASS xHCI target and batch limit preserve pending events without a second IRQ");
}
static void usb_timeout(XHost *hc){
    XSlot hub={.host=hc,.ready=1,.port=2,.route=1,.key_pending=123};
    XSlot child={.host=hc,.ready=1,.port=2,.route=0x21,.probe_due=42};
    XSlot peer={.host=hc,.ready=1,.port=2,.route=3};
    XSlot *slots[]={&hub,&child,&peer};
    hc->slots_used=slots;hc->used=3;
    parks=0;io_park=at_deadline;
    assert(channel_begin(&hub.ep0.channel,ticks()+100));
    assert(!xtransfer(&hub,&hub.ep0,0x1230,NULL)&&parks==1);
    assert(channel_draining(&hub.ep0.channel));
    assert(hub.retiring&&!hub.ready&&!hub.key_pending&&hc->due==1);
    assert(child.retiring&&!child.ready&&!child.probe_due);
    assert(!peer.retiring&&peer.ready);
    io_park=NULL;hc->slots_used=NULL;hc->used=0;
    puts("PASS xHCI timed-out transfer retires only the affected branch");
}
static void completions(void){
    // A shared engine pass may observe a finished DMA alongside a pending one.
    UINT32 entry[4]={0},mmio[8]={0},word=0;
    nv.mmio=(UINTN)mmio;
    NvCompletion cq={.entry=entry,.phase=1};
    RegisterCheck reg={&word,3,2,4,0};
    Engine e={100,50};
    assert(engine_poll(&e,nv_complete,&cq,128)==IO_PENDING&&e.delay==28);
    assert(engine_poll(&e,register_probe,&reg,120)==IO_PENDING&&e.delay==20);
    entry[3]=(1<<16)|42;
    assert(engine_poll(&e,nv_complete,&cq,128)==IO_DONE&&cq.info==entry[3]);
    word=6;assert(engine_poll(&e,register_probe,&reg,120)==IO_DONE);
    entry[3]=0;mmio[7]=2;word=~0u;
    assert(engine_poll(&e,nv_complete,&cq,128)==IO_FAILED);
    assert(engine_poll(&e,register_probe,&reg,120)==IO_FAILED);
    nv.mmio=0;
    puts("PASS shared NVMe completion, register match, fatal status and missing device");
}
static void dma_lifetime(void){
    EngineChannel d={0};
    uint32_t tag=channel_begin(&d,5);
    assert(tag&&channel_active(&d,tag)&&!channel_begin(&d,6));
    assert(!channel_cancel(&d,tag+1)&&channel_cancel(&d,tag));
    assert(!channel_cancel(&d,tag)&&!channel_begin(&d,7)&&channel_draining(&d));
    assert(!channel_retire(&d,tag+1)&&channel_draining(&d));
    assert(!channel_retire(&d,tag)&&!channel_pending(&d)&&channel_draining(&d));
    assert(!channel_begin(&d,9));
    channel_quiesce(&d);
    uint32_t next=channel_begin(&d,8);
    assert(next!=tag&&!channel_retire(&d,tag)&&channel_active(&d,next));
    assert(channel_retire(&d,next)&&!channel_retire(&d,next));
    d.generation=UINT32_MAX;
    assert(channel_begin(&d,0)==1);
    puts("PASS DMA cancellation, late retirement, stale generation and exact-once release");
}
static void nv_fixture(void){
    static StoragePages pages __attribute__((aligned(4096)));
    static UINT32 mmio[0x1100/4];
    zero((UINT8 *)&pages,sizeof pages);zero((UINT8 *)mmio,sizeof mmio);
    zero((UINT8 *)&nv,sizeof nv);zero((UINT8 *)&nv_io,sizeof nv_io);
    zero((UINT8 *)&nv_peer,sizeof nv_peer);
    nv.mmio=(UINTN)mmio;nv.dma=&pages;nv.stride=4;
    nv.stage=20;nv.vol.disk.bytes=512;nv.vol.disk.blocks=8;nv.vol.disk.count=64;nv.cursor[1].phase=1;
    nv.ns=7;lab_enabled=esp_enabled=1;
    hz=1000000;
}
// Test the actual shutdown wait against private MMIO. Advance directly to
// its deadline so a stalled controller cannot slow the host test.
static unsigned shutdown_parks,shutdown_status;
static int shutdown_resume(IoRequest *r){
    assert(r->step==probe_step&&r->cap==ticks_ms(1));
    ProbeWait *wait=r->ctx;
    Engine turn={wait->end-r->cap,INT64_MAX};
    assert(r->step(wait,&turn)==IO_PENDING&&turn.delay==r->cap);
    reg_set(0x1c,shutdown_status);
    turn.now=wait->end;
    shutdown_parks++;
    return r->step(wait,&turn);
}
static void shutdown_paths(void){
    nv_fixture();
    io_park=shutdown_resume;
    reg_set(0x14,~0u);
    assert(!power_storage()&&!shutdown_parks);
    reg_set(0x14,1);
    reg_set(0x1c,~0u);
    assert(!power_storage()&&!shutdown_parks);
    reg_set(0x14,1);
    reg_set(0x1c,1);
    shutdown_status=1;
    assert(!power_storage()&&shutdown_parks==1);
    assert(reg_get(0x14)==(1u|(1u<<14)));
    assert(!power_storage()&&shutdown_parks==1);
    reg_set(0x14,1);
    shutdown_status=9;
    assert(power_storage()&&shutdown_parks==2);
    reg_set(0x14,1);
    assert(power_storage()&&shutdown_parks==2);
    io_park=NULL;
    puts("PASS NVMe shutdown, absent registers, refused duplicate, timeout and boundary acknowledgement");
}
static void nv_post(unsigned pos,unsigned phase,UINT16 cid,unsigned status){
    volatile UINT32 *cq=nv.dma->q[1].cq[pos];
    cq[2]=1<<16;cq[3]=(status<<17)|(phase<<16)|cid;
}
// Return only the commands behind this doorbell. A future group's
// completion before submission would be a malformed queue.
static int nv_complete_batch(IoRequest *r){
    assert(r->step==nv_client_step&&nv.reserved);
    Cursor *c=&nv.cursor[1];
    unsigned tail=reg_get(0x1008);
    assert(c->head<tail&&tail<=6&&tail==c->tail);
    for(unsigned i=c->head;i<tail;i++)nv_post(i,1,tail+c->head-i,0);
    Engine e={ticks(),hz};
    return io_resume(r,&e);
}
static void nv_batch(void){
    nv_fixture();
    static UINT8 dst[41*512+1];
    assert(!nv_begin(LAB_READ,LAB_COUNT-8,9,NULL)&&!nv_begin(LAB_READ,0,NV_READ_SECTORS+1,NULL));
    assert(!nv_begin(LAB_WRITE,0,9,dst)&&!nv_begin(ESP_WRITE,0,9,dst)&&!nv_begin(ESP_READ,0,9,NULL));
    assert(!nv.cursor[1].tail&&!reg_get(0x1008));
    // Cross the SQ, CQ phase and 16-bit CID boundaries in one request.
    Cursor *c=&nv.cursor[1];
    *c=(Cursor){.head=14,.tail=14,.cid=65533,.phase=1};
    for(unsigned i=0;i<14;i++)nv_post(i,1,0,0);
    UINT32 id=nv_begin(LAB_READ,LAB_COUNT-26,26,NULL);
    assert(id&&reg_get(0x1008)==2&&c->cid==1);
    for(unsigned i=0;i<4;i++){
        UINT32 *sq=nv.dma->q[1].sq[(14+i)%QDEPTH];
        assert(sq[0]==((UINT32)(UINT16)(65534+i)<<16|2)&&sq[1]==7);
        assert(u64le((UINT8 *)(sq+6))==(UINTN)nv.dma->data+i*4096&&!sq[8]&&!sq[9]);
        assert(u64le((UINT8 *)(sq+10))==LAB_FIRST+LAB_COUNT-26+i*8&&sq[12]==(i==3?1:7));
    }
    nv_post(14,1,0,0);nv_post(15,1,65534,0);
    Engine e={nv_io.lease.end-1,1000};
    assert(nv_step(&id,&e)==IO_PENDING&&c->head==0&&!c->phase&&e.delay==1);
    assert(!nv_begin(LAB_WRITE,0,1,dst));
    nv_post(0,0,1,0);nv_post(1,0,65535,0);
    e.now++;
    assert(nv_step(&id,&e)==IO_DONE&&reg_get(0x100c)==2&&!channel_busy(&nv_io.lease));
    // The caller sees LBA order even if each group completes in reverse.
    nv_fixture();
    for(unsigned i=0;i<sizeof nv.dma->data;i++)nv.dma->data[i]=1+i/512;
    io_park=nv_complete_batch;
    assert(lab_blocks(0,20,41,dst)&&!dst[41*512]&&nv_io.lease.generation==2);
    for(unsigned i=0;i<41*512;i++)assert(dst[i]==1+(i/512)%32);
    nv_fixture();
    assert(lab_blocks(1,0,9,dst)&&nv_io.lease.generation==2);
    assert(nv.dma->q[1].sq[0][12]==((1u<<30)|7)&&nv.dma->q[1].sq[1][12]==(1u<<30));
    assert(nv.dma->data[0]==dst[4096]);
    nv_fixture();
    assert(esp_blocks(0,0,9,dst)&&nv_io.lease.generation==2);
    io_park=NULL;
    puts("PASS NVMe read groups, range gates, partial final page, out-of-order CQ and CID wrap");
}
static void nv_batch_errors(void){
    nv_fixture();
    UINT8 dst[9*512]={0};
    nv.dma->data[0]=nv.dma->data[4096]=1;
    nv_post(0,1,1,0);nv_post(1,1,2,1);
    assert(!lab_blocks(0,0,9,dst)&&!dst[0]&&!dst[4096]);
    nv_fixture();
    UINT32 id=nv_begin(LAB_READ,0,9,NULL);
    Engine e={nv_io.lease.end-1,1000};
    nv_post(0,1,2,7);
    assert(nv_step(&id,&e)==IO_PENDING&&nv.err==7&&channel_active(&nv_io.lease,id));
    nv_post(1,1,1,0);
    assert(nv_step(&id,&e)==IO_FAILED&&nv.err==7&&!channel_busy(&nv_io.lease)&&!nv_begin(LAB_READ,0,1,NULL));
    for(unsigned fault=0;fault<4;fault++){
        nv_fixture();id=nv_begin(LAB_READ,0,9,NULL);
        nv_post(0,1,2,0);
        if(fault<3)nv_post(1,1,fault==0?2:fault==1?3:1,0);
        if(fault==2)nv.dma->q[1].cq[1][2]=0;
        e.now=nv_io.lease.end;
        assert(nv_step(&id,&e)==(fault==3?IO_TIMEOUT:IO_FAILED));
        assert(channel_draining(&nv_io.lease)&&nv.cursor[1].head==1);
        assert(!nv_begin(LAB_READ,0,1,NULL));
    }
    puts("PASS NVMe command error drains siblings, duplicate, stale, wrong SQ and timeout quarantine");
}
// Hold a client stack open while a second simulated task enters the same
// API. Neither request is allowed to borrow or release the other's buffer.
static unsigned nv_turn;
static int nv_overlap(IoRequest *r){
    assert(r->step==nv_client_step&&r->ctx==r->owner);
    Engine e={ticks(),hz};
    if(!nv_turn++){
        assert(nv.reserved==1&&reg_get(0x1008)==4&&!nv_queue_idle());
        assert(!nv_begin(READ_SECTOR,0,1,NULL));
        UINT8 second[17*512+1]={0};
        assert(lab_blocks(0,40,17,second)&&nv_turn==2&&nv.reserved==1);
        assert(second[0]==0xb0&&second[8192]==0xb2&&!second[17*512]);
        assert(nv_io.pending==1&&!channel_busy(&nv_peer.lease));
        nv_post(6,1,4,0);
    }else{
        assert(nv_turn==2&&nv.reserved==3&&reg_get(0x1008)==7);
        for(unsigned i=0;i<7;i++){
            UINT32 *sq=nv.dma->q[1].sq[i];
            assert(u64le((UINT8 *)(sq+6))==(UINTN)nv.dma->data+4096*i);
            nv.dma->data[4096*i]=(i<4?0xa0:0xac)+i;
        }
        unsigned tags[]={2,7,1,5,3,6};
        for(unsigned i=0;i<6;i++)nv_post(i,1,tags[i],0);
    }
    return io_resume(r,&e);
}
// Simulate a writer arriving behind an active read. A later ESP request
// times out while queued. It must never have appeared on the SQ.
static int nv_ordered(IoRequest *r){
    Engine e={ticks(),hz};
    NvWait reader={.shared=1};
    switch(nv_turn++){
    case 0:{
        assert(r->step==probe_step&&nv.first==r->owner&&nv.first==nv.last);
        assert(nv_admit(&reader)==IO_PENDING);
        UINT8 b[512]={1};
        assert(!esp_blocks(1,0,1,b)&&nv.first==nv.last&&!nv.first->next);
        assert(!reg_get(0x1008)&&!nv.dma->data[0]);
        nv.reserved=0;
        assert(nv_admit(&reader)==IO_PENDING);
        break;
    }
    case 1:
        assert(r->step==probe_step&&nv.last==r->owner&&nv.first->next==nv.last);
        e.now=((ProbeWait *)r->ctx)->end;
        break;
    case 2:
    case 3:{
        unsigned chunk=nv_turn-3;
        assert(r->step==nv_client_step&&nv.reserved==NV_EXCLUSIVE&&!nv.first&&!nv.last);
        assert(reg_get(0x1008)==chunk+1&&nv.cursor[1].head==chunk);
        UINT32 *sq=nv.dma->q[1].sq[chunk];
        assert(sq[12]==((1u<<30)|(chunk?0:7))&&nv.dma->data[0]==0xa0+chunk);
        assert(u64le((UINT8 *)(sq+10))==LAB_FIRST+32+8*chunk);
        assert(nv_admit(&reader)==IO_PENDING);
        nv_post(chunk,1,chunk+1,0);
        break;
    }
    default:assert(0);
    }
    return io_resume(r,&e);
}
static void nv_fifo(void){
    nv_fixture();
    UINT8 b[NV_GROUP_BYTES]={0};
    nv_turn=0;io_park=nv_overlap;
    assert(lab_blocks(0,0,32,b)&&nv_queue_idle()&&nv_turn==2);
    for(unsigned i=0;i<4;i++)assert(b[4096*i]==0xa0+i);
    puts("PASS independent NVMe readers, interleaved CQEs, isolated DMA and second caller finishing first");
    nv_fixture();
    nv_turn=0;io_park=nv_ordered;
    NvWait prior={.shared=1};
    assert(nv_reserve(&prior)&&prior.mask==1);
    assert(lab_blocks(1,32,9,b)&&nv_turn==4&&nv_queue_idle()&&!nv.err);
    io_park=NULL;
    nv_fixture();
    nv_post(0,1,1,8);
    assert(!lab_blocks(1,0,9,b)&&reg_get(0x1008)==1&&nv.err==8&&nv_queue_idle());
    puts("PASS NVMe FIFO writer barrier, queued ESP expiry, FUA order and no retry after error");
    for(unsigned fault=0;fault<3;fault++){
        nv_fixture();
        UINT32 a=nv_begin_group(&nv_io,LAB_READ,0,8,NULL);
        nv.cursor[1].cid=UINT16_MAX; // Simulate the next reader lapping the first.
        UINT32 z=nv_begin_group(&nv_peer,LAB_READ,20,16,NULL);
        assert(a&&z&&nv_io.cid==1&&nv_peer.cid==3);
        Engine e={nv_io.lease.end-1,100};
        if(!fault){
            nv_post(0,1,1,0);
            io_again=0;
            assert(nv_poll(&nv_peer,z,&e)==IO_PENDING&&!e.delay&&io_again);
            io_again=0;
            assert(nv_poll(&nv_io,a,&e)==IO_DONE&&channel_active(&nv_peer.lease,z));
            nv_post(1,1,3,0);nv_post(2,1,2,0);
            assert(nv_poll(&nv_peer,z,&e)==IO_DONE&&nv_queue_idle());
        }else{
            if(fault==1)e.now++;
            else nv_post(0,1,42,0);
            assert(nv_poll(&nv_peer,z,&e)==(fault==1?IO_TIMEOUT:IO_FAILED));
            assert(nv_poll(&nv_io,a,&e)==IO_FAILED&&channel_draining(&nv_io.lease));
            assert(channel_draining(&nv_peer.lease)&&!nv_queue_idle()&&!lab_blocks(0,0,1,b));
        }
    }
    puts("PASS NVMe live CID collision avoidance, wake borrowing and shared quarantine on invalid completion or timeout");
}
static void read_pair(void){
    nv_fixture();
    IoPair pair={.ticket=nv_begin(READ_SECTOR,1,1,NULL)};
    IoWork join={0};
    assert(pair.ticket&&io_submit(&pair.read,paired_sector,&pair,&nv));
    assert(io_submit(&join,paired_join,&pair,&join));
    UINT64 now=nv_io.lease.end-10;
    io_advance(&(Engine){now,100});
    assert(pair.waiter==&join&&!join.result);
    volatile UINT32 *cq=nv.dma->q[1].cq[0];
    cq[2]=1<<16;cq[3]=(1<<16)|nv.cursor[1].cid;
    nv.dma->data[510]=0x55;nv.dma->data[511]=0xaa;
    nv_irqs++;io_post(WAKE_STORAGE);
    io_advance(&(Engine){now+1,100});
    assert(pair.read.result==IO_DONE&&!pair.waiter&&io_work==&join);
    io_advance(&(Engine){now+2,100});
    assert(join.result==IO_DONE&&!io_live());
    puts("PASS paired transfer wakes its waiting client on the next dispatch");
}
static void nv_lifetime(void){
    read_pair();
    nv_batch();
    nv_batch_errors();
    nv_fifo();
    nv_fixture();
    UINT32 id=nv_begin(READ_SECTOR,1,1,NULL);
    assert(id&&nv.cursor[1].tail==1);
    UINT32 stale=id+1;
    Engine e={nv_io.lease.end-1,1000};
    assert(nv_step(&stale,&e)==IO_FAILED&&nv_step(&id,&e)==IO_PENDING&&e.delay==1);
    volatile UINT32 *cq=nv.dma->q[1].cq[0];
    cq[2]=1<<16;cq[3]=(1<<16)|nv.cursor[1].cid;
    e.now++;
    assert(nv_step(&id,&e)==IO_DONE&&!channel_busy(&nv_io.lease)&&nv.cursor[1].head==1);
    assert(nv_step(&id,&e)==IO_FAILED);
    id=nv_begin(READ_SECTOR,2,1,NULL);
    assert(id);e.now=nv_io.lease.end;
    assert(nv_step(&id,&e)==IO_TIMEOUT&&channel_draining(&nv_io.lease));
    cq=nv.dma->q[1].cq[1];cq[2]=1<<16;cq[3]=(1<<16)|nv.cursor[1].cid;
    nv.dma->data[0]=91;
    UINT8 src[512]={0};
    lab_enabled=1;
    assert(!lab_blocks(1,0,1,src)&&nv.dma->data[0]==91);
    assert(nv_step(&id,&e)==IO_FAILED&&nv.cursor[1].head==1);
    assert(channel_draining(&nv_io.lease)&&nv.err==0x10000);
    puts("PASS NVMe boundary success, stale ticket and DMA page quarantined on timeout");
}
static void worker_wake(void){
    uint64_t until=0;
    hz=1000000;
    assert(await_worker(10,&until,1)==2&&until==100010&&command_wake.due==until);
    assert(wake_at_ticks(85));
    assert(await_worker(80,&until,1)==2&&command_wake.due==until);
    assert(wake_cancel());
    assert(await_worker(100000,&until,1)==2&&command_wake.due==until);
    assert(await_worker(until,&until,1)==-2&&!timers.head);
    worker_irqs=1;until=0;
    assert(await_worker(42,&until,1)==2&&command_wake.due==until);
    assert(await_worker(43,&until,0)==2&&command_wake.due==143);
    assert(await_worker(52,&until,1)==2&&command_wake.due==143);
    assert(timer_cancel(&command_wake));worker_irqs=0;
    puts("PASS worker reply uses IPI from first command, snapshot retry preserves earlier deadline");
}
static void other_timer(NativeTimer *t,uint64_t late){(void)t;(void)late;}
static void callback_ids(void){
    uint64_t a[15+CPU_LIMIT];
    hz=1000000;
    msi_live=IRQ_MSI;lab_irqs(a);assert(a[4]==IRQ_MSI);
    msi_live=IRQ_NONE;lab_irqs(a);assert(!a[4]);
    TimerCallback cb[]={NULL,sample_load,sample_status,io_test_alarm,other_timer};
    for(unsigned i=0;i<sizeof cb/sizeof *cb;i++){
        worst_callback=cb[i];
        assert(lab_irqs(a)==i&&a[15]==clock_irqs);
    }
    worst_callback=NULL;
    puts("PASS timer report labels for no lateness, load, status, I/O and other callbacks");
}
static void partial_start(void){
    static uint32_t pages[CPU_LIMIT-1][1024];
    cpu_topology.count=CPU_LIMIT;
    worker_count=CPU_LIMIT-1;
    for(unsigned i=0;i<worker_count;i++){
        speed_pages[i]=pages[i];
        pages[i][AP_ID/4]=pages[i][AP_EXPECTED_ID/4]=i+1;
        pages[i][AP_ACK/4]=pages[i][AP_SPEED/4]=256;
        pages[i][AP_TIMER_COUNT/4]=1;
    }
    pages[2][AP_TIMER_COUNT/4]=0;
    pages[5][AP_ID/4]=3;
    pages[10][AP_ACK/4]=0;
    assert(workers_ticking(NULL)==IO_PENDING);
    assert(!worker_online(3)&&!worker_online(6)&&!worker_online(11));
    assert(worker_online(1)&&worker_online(63)&&!worker_online(64));
    uint64_t a[15+CPU_LIMIT]={0};
    lab_irqs(a);assert(a[15+63]==1&&!a[15+3]);
    pages[2][AP_TIMER_COUNT/4]=1;
    pages[5][AP_ID/4]=6;
    pages[10][AP_ACK/4]=256;
    assert(workers_ticking(NULL)==IO_DONE&&workers_online==UINT64_MAX-1);
    workers_online=worker_count=cpu_topology.count=0;
    puts("PASS partial AP startup, identity, missing acknowledgement, timer and 64-CPU IRQ bounds");
}
static volatile uintptr_t test_irq;
static int probes,ready_on;
static int count_probes(void *ctx){
    assert(ctx==&probes);
    if(++probes==1)test_irq++; // edge inside the initial probe
    return probes==ready_on;
}
static int irq_park(IoRequest *r){
    assert(r->cap==INT64_MAX&&probes==1);
    Engine e={UINT64_MAX-4,r->cap};
    assert(!io_resume(r,&e)&&probes==2&&e.delay==5);
    for(int i=0;i<50;i++){
        e=(Engine){UINT64_MAX-1,r->cap};
        assert(!io_resume(r,&e)&&probes==2&&e.delay==2);
    }
    test_irq++;
    e=(Engine){UINT64_MAX,1};
    assert(!io_resume(r,&e)&&probes==3&&e.delay==1);
    return io_resume(r,&(Engine){0,r->cap});
}
static void irq_wait_test(void){
    io_park=irq_park;
    const int completion[]={1,4,5};
    for(unsigned i=0;i<3;i++){
        probes=0;ready_on=completion[i];
        int rc=io_irq_probe(count_probes,&probes,NULL,&test_irq,WAKE_WORKER,0);
        assert(rc==(ready_on==5?IO_TIMEOUT:IO_DONE));
        assert(probes==(ready_on==1?1:4));
    }
    io_park=NULL;
    puts("PASS IRQ during submission, unrelated wakes, coalescing and wraparound timeout");
}
static void callback_pair(void){
    uint64_t v[17]={0};
    hz=1000000;
    monitor_cpu.cpu.d=16;
    clock_irqs=UINT64_MAX;
    assert(lab_sample(8,v,1)==-1&&irq_scope.callback);
    lab_sample_cancel();
    assert(!command_wake.fire&&!timers.head&&!timers.tail&&!irq_scope.callback);
    assert(lab_sample(8,v,1)==-1&&irq_scope.callback);
    // Wrap, direct, early, stale, multiple IRQs, then a stamp after entry.
    for(unsigned i=0;i<6;i++){
        uint64_t due=ordered_time();
        timed_sample.window.next=due;
        assert(sample_pending(due,8)==-1&&irq_scope.callback&&irq_wait_mode==IRQ_IDLE);
        if(i!=1)clock_irqs++;
        if(i==4)clock_irqs++;
        if(i!=1&&i!=3){
            irq_sequence=clock_irqs;
            irq_stamp=i==5?due+UINT32_MAX:due-(i==2);
        }
        assert(timer_dispatch(due)==TIMER_WOKE&&!command_wake.queue&&irq_scope.callback);
        assert(command_wake.fire==sample_callback&&timers.woke);
        timers.woke=0;
        assert(timed_sample.deadline.count==i+1);
    }
    assert(timed_sample.late.count==2&&timed_sample.direct==1);
    assert(timed_sample.early==1&&timed_sample.missing==2);
    timed_sample.window.count=5;
    timed_sample.window.left=1;
    assert(lab_sample(8,v,0)==6&&v[1]==6&&v[2]==2&&v[6]==1&&v[7]==1&&v[8]==2);
    assert(!command_wake.fire&&!command_wake.queue);
    assert(!irq_scope.callback&&v[13]==6&&v[14]<=v[15]&&v[15]<=v[16]);
    assert(v[1]+v[11]==GAP_SAMPLES);
    assert(lab_sample(8,v,1)==-1&&!timed_sample.direct&&!timed_sample.early&&
           !timed_sample.missing&&!timed_sample.late.count&&!timed_sample.deadline.count);
    lab_sample_cancel();
    // This IRQ entered a tick early. The rearm read reaches the deadline
    // and the callback must keep the original stamp across a later IRQ.
    assert(lab_sample(10,v,1)==-1);
    uint64_t due=ordered_time();
    timed_sample.window.next=due;
    timed_sample.window.left=1;
    assert(sample_pending(due,10)==-1);
    uint64_t entry=irq_stamp=due-1;
    assert(!queue_irq(&timers,&entry,ordered_time)&&command_wake.delivered);
    assert(!tick_before(timed_sample.entered,due));
    irq_stamp=timed_sample.entered;
    assert(timer_dispatch(due)==TIMER_WOKE);
    assert(lab_sample(10,v,0)==1&&v[2]==0&&v[7]==1&&v[13]==1);
    // A latched device or an expired wait must never enter the idle loop.
    device_pending=1;
    assert(!clock_wait(due,1)&&!device_pending);
    assert(!clock_wait(due,0)&&!irq_scope.wait);
    monitor_cpu.cpu.d=0;
    clock_irqs=0;
    timers=(TimerQueue){0};
    worst_callback=NULL;
    puts("PASS callback accounting, IRQ wrap, stale stamps, missed periods and cancellation");
}
int main(void){
    callback_pair();
    irq_wait_test();
    hz=1000000;
    partial_start();
    EFI_TIME epoch={.Year=1970,.Month=1,.Day=1};
    assert(!wall_valid&&!wall_seconds(3));
    assert(wall_seed(epoch,UINT64_MAX-499999)&&wall_seconds(500000)==1);
    EFI_TIME leap={.Year=2024,.Month=2,.Day=29,.Hour=23,.Minute=59,.Second=59};
    assert(wall_seed(leap,1)&&wall_seconds(1)==1709251199&&wall_seconds(1000001)==1709251200);
    leap.Year=2100;
    assert(!wall_seed(leap,0)&&wall_seconds(1)==1709251199);
    puts("PASS boot clock seeding, NTFS timestamp rollover, TSC wrap and invalid leap day");
    callback_ids();
    idle_deadlines();
    probe_paths();
    completions();
    dma_lifetime();
    worker_wake();
    XHost hosts[2]={0};
    unsigned called=0;
    for(unsigned i=0;i<2;i++){
        hosts[i].state=X_RUNNING;hosts[i].mode=IRQ_MSI;hosts[i].source=i;
        hosts[i].op=(void *)regs[i];
        hosts[i].cycle=1;
        hosts[i].events=rings[i];
        hosts[i].intr=(UINT8*)regs[i];
        rings[i][0][3]=(32u<<10)|1;
    }
    xhosts=hosts;xhost_count=2;nic_key=1;usb_notices[1]++;usb_irqs++;
    static Area sim;
    ring=&sim;ring->r[rd].flags=OWN;
    Engine turn={500,9000};msi_live=1;
    lab_transport(step,&called);
    engine_progress(&turn,hosts,0);
    assert(called==1&&!hosts[0].head&&hosts[1].head==1);
    assert(!hosts[0].backlog&&!usb_deferred);
    rx_held=1;usb_notices[0]++;usb_irqs++;
    engine_progress(&turn,hosts+1,0);
    assert(called==1&&hosts[0].head==1&&hosts[1].head==1);
    rx_held=0;session_ended=1;
    engine_progress(&turn,NULL,0);assert(called==1);
    session_ended=0;lab_transport(NULL,NULL);
    engine_progress(&turn,NULL,0);assert(called==1);
    assert(turn.delay==1000);
    lab_transport(step,&called);
    turn=(Engine){600,9000};engine_progress(&turn,NULL,0);
    assert(called==2&&turn.delay==1000);
    turn=(Engine){610,9000};engine_progress(&turn,NULL,0);
    assert(called==2&&turn.delay==990); // An unrelated wake cannot shift a TCP alarm.
    turn=(Engine){1600,9000};engine_progress(&turn,NULL,0);
    assert(called==3&&turn.delay==1000);
    ether_irqs++;turn=(Engine){1620,9000};engine_progress(&turn,NULL,0);
    assert(called==4&&turn.delay==1000);
    ring->r[rd].flags=0;turn=(Engine){1630,9000};engine_progress(&turn,NULL,0);
    assert(called==5);
    msi_live=0;ether_irqs++;ring->r[rd].flags=OWN;
    turn=(Engine){1640,9000};engine_progress(&turn,NULL,0);
    assert(called==6&&turn.delay==1000);
    lab_transport(NULL,NULL);
    puts("PASS parked TCP deadline, independent IRQ, queued descriptor without a polling cap");
    assert(channel_begin(&hosts->command.channel,20));
    XCompletion request=xcompletion(hosts,&hosts->command,0x1230,NULL);
    hosts->command.wait=&request;
    Engine e={17,200};
    assert(xirq_step(&request,&e)==IO_PENDING&&e.delay==3);
    usb_notices[0]++;usb_irqs++;
    rings[0][1][0]=0x1230;rings[0][1][2]=1<<24;rings[0][1][3]=(33u<<10)|1;
    assert(xirq_step(&request,&e)==IO_DONE&&hosts[0].head==2);
    hosts->command.wait=NULL;
    usb_backlog(hosts);
    usb_timeout(hosts);
    nv_lifetime();
    shutdown_paths();
    boot_loading=0;provisioned=1;panel.phase=NET_ONLINE;panel.ssh=1;
    web_online=0;session_ended=0;power_active=0;nic_key=1;
    ssh_toggle();assert(!net_host.paused);
    web_online=1;panel.ssh=0;ssh_toggle();assert(!net_host.paused);
    panel.ssh=1;
    established[0].port=30000;ssh_toggle();assert(!net_host.paused);
    established[0].port=0;web_state=WEB_ACTIVE;ssh_toggle();assert(!net_host.paused);
    web_state=WEB_IDLE;remote_job.run=callback_ids;ssh_toggle();assert(!net_host.paused);
    remote_job.run=NULL;ssh_toggle();assert(net_host.paused&&!session_ended);
    session_ended=0;ssh_toggle();assert(!net_host.paused&&!session_ended);
    session_ended=0;provisioned=0;ssh_toggle();assert(!net_host.paused);
    puts("PASS SSH lifecycle only between clients on a provisioned machine");
    puts("PASS I/O progress, owner exclusion, reentry, borrowed RX and cancelled sessions");
}
