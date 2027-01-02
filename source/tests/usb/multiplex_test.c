// In-memory xHCI events. Inject independent work while a caller is parked.
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "native.c"

static XTrb events[256],commands[256],rx[256],tx[256];
static UINT32 regs[16],db[4];
static _Alignas(4096) UINT8 data[4096];
static UINT8 input[4096],output[4096];
static XHost hc;
static XSlot disk,peer,*slots[2];
static unsigned pass;
// Inspecting an external class binding must not query a volume.
unsigned usb_writable(unsigned i){(void)i;abort();}
unsigned usb_volume_type(unsigned i){(void)i;abort();}
// Run startup on the test stack. A missing BAR must never park a task.
void io_switch(uint64_t **saved){
    assert(executing&&saved==&executing->sp&&!executing->wait&&executing->run);
    unsigned before=usb_starting;
    executing->run();
    assert(before==usb_starting+1);
    executing->run=NULL;
}

static void setup(void){
    for(unsigned i=0;i<256;i++)events[i][3]=0;
    hc=(XHost){.state=X_RUNNING,.mode=IRQ_MSI,.cycle=1,.events=events,.intr=(void*)regs,.op=(void*)(regs+8),
               .db=(void*)db,.used=2,.slots_used=slots,.command={commands,0,1}};
    xhosts=&hc;xhost_count=1;
    slots[0]=&disk;slots[1]=&peer;
    disk=(XSlot){.host=&hc,.slot=1,.port=1,.ready=1,.cls=USB_STORAGE,
                 .capacity=8192,.sector_size=512,.writable=1,.data=data,.input=input,
                 .rx={.p=rx,.cycle=1,.ep=3,.kind=USB_PIPE_BULK,.payload=64},
                 .tx={.p=tx,.cycle=1,.ep=4,.kind=USB_PIPE_BULK,.payload=64}};
    peer=(XSlot){.host=&hc,.slot=2,.port=2,.ready=1};
    pass=io_again=0;
    assert(usb_idle());
}
static void event(unsigned n,UINT64 ptr,unsigned type,unsigned slot,unsigned ep,unsigned status){
    volatile UINT32 *p=hc.events[hc.head+n];
    p[0]=ptr;p[1]=ptr>>32;p[2]=status;p[3]=(slot<<24)|(ep<<16)|(type<<10)|1;
}
static int resume(IoRequest *r){
    assert(!r->owner&&r->step==xirq_step);
    Engine e={ticks(),r->cap};
    return io_resume(r,&e);
}
static int nested(IoRequest *r){
    assert(!usb_idle());
    if(!pass++){
        unsigned id=0;
        assert(xcmd(&hc,9,0,0,&id)&&id==7);
        assert(hc.waits==1&&disk.rx.wait&&!hc.command.wait);
    }else{
        assert(pass==2&&hc.waits==2&&hc.command.wait&&disk.rx.wait&&io_locked(&hc.command_lock));
        event(0,0x120,33,1,0,1u<<24); // Same address, wrong event type.
        event(1,0x120,32,2,3,1u<<24); // Wrong slot.
        event(2,0x120,32,1,4,1u<<24); // Wrong endpoint.
        event(3,0x120,32,1,3,1u<<24);
        events[hc.head+3][3]|=4; // Event data, not a TRB address.
        event(4,0x120,32,1,3,(13u<<24)|7);
        event(5,0x120,32,1,3,1u<<24); // Duplicate completion.
        event(6,(UINTN)commands[0],33,7,0,1u<<24);
        usb_irqs++;usb_progress(NULL,0);
        assert(hc.head==7&&io_again&&!channel_busy(&hc.command.channel)&&!channel_busy(&disk.rx.channel));
    }
    return resume(r);
}
static int bot(IoRequest *r){
    XCompletion *w=disk.rx.wait?disk.rx.wait:disk.tx.wait;
    assert(w&&w->device==&disk&&disk.users==1&&io_locked(&disk.serial));
    unsigned index=pass++%3;
    if(!index){
        assert(!memcmp(data,"USBC",4)&&data[15]==0x28&&data[4]==disk.tag);
        assert(data[22]==0&&data[23]==(disk.tag==1?8:1));
    }else if(index==1)memset(data,disk.tag,4096);
    else{
        UINT8 *csw=input+3840;
        memset(csw,0,13);memcpy(csw,"USBS",4);csw[4]=disk.tag;
    }
    assert(channel_pending(&w->ring->channel)==1);
    event(0,w->target,32,1,w->ring->ep,1u<<24);
    usb_irqs++;usb_progress(NULL,0);
    return resume(r);
}
static int removed(IoRequest *r){
    XCompletion *w=disk.rx.wait?disk.rx.wait:disk.tx.wait;
    assert(w&&w->device==&disk&&disk.users==1);
    retire_branch(&hc,1,0);
    assert(!xpin(&disk)&&!xpick(&hc,ticks())&&!hc.due);
    peer.probe_due=1;
    assert(xpick(&hc,ticks())==2);
    peer.probe_due=0;hc.due=0;
    assert(channel_draining(&w->ring->channel));
    event(0,w->target,32,1,w->ring->ep,(1u<<24)|12);
    unsigned head=hc.head;
    assert(resume(r)==IO_FAILED&&hc.head==head);
    usb_irqs++;usb_progress(NULL,0);
    assert(hc.head==head+1&&w->result==IO_FAILED&&!*w->residual);
    EngineChannel *c=&w->ring->channel;
    assert(!channel_pending(c)&&!channel_begin(c,0));
    return IO_FAILED;
}
// Simulate an unrelated wake with a staged but unannounced completion.
// Check normal delivery, a lost notification and a genuinely absent TD.
static unsigned irq_case;
static int interrupt_wait(IoRequest *r){
    assert(r->step==xirq_step&&r->cap==INT64_MAX);
    XCompletion *w=r->ctx;
    UINT64 end=w->ring->channel.end;
    Engine turn={end-hz,INT64_MAX};
    if(irq_case!=2)event(0,w->target,32,1,3,1u<<24);
    usb_more=1; // A different controller still has work.
    assert(io_resume(r,&turn)==IO_PENDING&&turn.delay==hz&&!hc.head);
    usb_more=0;
    if(!irq_case)usb_irqs++;
    else turn.now=end;
    int rc=io_resume(r,&turn);
    assert(rc==(irq_case==2?IO_TIMEOUT:IO_DONE));
    return rc;
}
static int probe_interrupt(IoRequest *r){
    XCompletion *w=r->ctx;
    assert(w->hc==&hc&&w->ring==&hc.command&&hc.state==X_PROBING);
    event(0,w->target,33,0,0,1u<<24);
    Engine e={w->ring->channel.end-1,INT64_MAX};
    assert(io_resume(r,&e)==IO_PENDING&&!hc.head&&e.delay==1);
    usb_notices[1]++;usb_irqs++;
    assert(io_resume(r,&e)==IO_PENDING&&!hc.head);
    if(irq_case){usb_notices[0]++;usb_irqs++;}
    e.now++;
    return io_resume(r,&e);
}
static void interrupt_waits(void){
    // A DMA completion without an IRQ cannot pass the startup probe.
    for(irq_case=0;irq_case<2;irq_case++){
        setup();xhost_count=2;hc.state=X_PROBING;io_park=probe_interrupt;
        assert(xcmd(&hc,23,0,0,NULL)==irq_case);
        assert(hc.head==irq_case&&hc.command_fault==!irq_case);
    }
    for(irq_case=0;irq_case<3;irq_case++){
        setup();io_park=interrupt_wait;
        assert(channel_begin(&disk.rx.channel,ticks()+2*hz));
        assert(xtransfer(&disk,&disk.rx,0x4560,NULL)==(irq_case!=2));
        assert(disk.retiring==(irq_case==2));
    }
    io_park=NULL;
    puts("PASS IRQ-only wait, unrelated wake, boundary completion and lost IRQ timeout");
}
static int timeout(IoRequest *r){
    assert(r->step==xirq_step);
    Engine e={((XCompletion *)r->ctx)->ring->channel.end,r->cap};
    return io_resume(r,&e);
}
static unsigned returned;
static void bulk_done(UsbTransfer *r,enum UsbDeviceEvent result,unsigned bytes){
    assert(!r->queued&&!r->next&&r->data==data+returned*64);
    assert(result==(returned?USB_DEV_CANCELLED:USB_DEV_COMPLETE));
    assert(bytes==(returned?0u:57u));
    returned++;
}
static _Alignas(4096) UINT8 arena[16][4096];
static unsigned used_pages;
static void *test_page(void *owner,unsigned n){
    static _Alignas(65536) UINT8 large[8][65536+65536];
    static unsigned ext;
    if(n>1){assert(ext<8);return large[ext++];}
    assert(owner==&disk&&used_pages<16);
    return arena[used_pages++];
}
// Count actual page requests. Fail metadata and data growth separately,
// then retry and return the jobs in a different order from submission.
static unsigned payload_pages,headers,blocks,freed,deny;
static void *pool_page(void *owner,unsigned n){
    (void)owner;
    if(deny==n+1){deny=0;return NULL;}
    if(n)payload_pages+=n;else headers++;
    blocks++;
    unsigned size=(n?n:1)*4096;
    return aligned_alloc(size,size);
}
static void pool_free(void *p){freed++;free(p);}
static void pool_test(void){
    UsbBinding b={.allocate=pool_page};
    UsbJob *pending[192];
    deny=2;
    assert(!usb_job_get(&b,4096)&&!b.used&&!b.pages);
    for(unsigned i=0;i<192;i++){
        if(i==USB_INLINE_JOBS){
            deny=1;
            assert(!usb_job_get(&b,64));
        }
        pending[i]=usb_job_get(&b,64);
        assert(pending[i]);
        memset(pending[i]->request.data,i,64);
    }
    assert(payload_pages==3&&headers==(192-USB_INLINE_JOBS+USB_BLOCK_JOBS-1)/USB_BLOCK_JOBS);
    for(unsigned i=0;i<192;i++){
        unsigned index=(i*17)%192;
        UsbJob *j=pending[index];
        for(unsigned k=0;k<64;k++)assert(j->request.data[k]==index);
        usb_job_put(&b,j);
    }
    unsigned allocated=blocks;
    for(unsigned i=0;i<192;i++)assert((pending[i]=usb_job_get(&b,i%65)));
    assert(blocks==allocated);
    for(unsigned i=0;i<192;i++)usb_job_put(&b,pending[i]);
    for(unsigned n=0;n<=65536;n++){
        UsbJob *j=usb_job_get(&b,n);
        assert(j&&j->request.bytes==n&&usb_host_span(j->request.data,n));
        unsigned capacity=64u<<j->bucket;
        assert(n<=capacity&&(!j->bucket||n>capacity/2));
        if(n)j->request.data[n-1]=42;
        usb_job_put(&b,j);
    }
    assert(!usb_job_get(&b,65537)&&!usb_job_get(&b,~0u));
    usb_jobs_release(&b,pool_free);
    assert(freed==blocks);
    b=(UsbBinding){.allocate=pool_page};
    payload_pages=headers=0;
    for(unsigned i=0;i<USB_INLINE_JOBS;i++)assert(usb_job_get(&b,4096));
    assert(payload_pages==USB_INLINE_JOBS&&!headers);
    usb_jobs_release(&b,pool_free);
    assert(freed==blocks);
    puts("PASS all 65537 request lengths, 192 live jobs, growth failures, reuse and teardown");
}
static unsigned class_events[3];
static void class_event(UsbClass *d,unsigned event){
    class_events[event]++;
    if(event==USB_CLASS_DETACH){assert(!d->bound);return;}
    assert(d->bound&&d->bound->driver==d);
    if(event==USB_CLASS_DONE)assert(d->bound->completed->request.actual==57);
}
static int discover(XSlot *s,unsigned n){
    UsbConfig cfg;
    if(!usb_parse_config(&cfg,s->data,n,s->speed,0))return 0;
    assert(!cfg.function.cls);
    return usb_class_discover(s,&cfg);
}
static void endpoint_batch(void){
    const UINT8 first[]={7,5,0x83,3,64,0,1},second[]={7,5,4,2,0,2,0};
    unsigned both=(1u<<7)|(1u<<8);
    // Successful publication, a controller refusal, and a missing reply
    // must each leave the complete set in one well-defined state.
    for(unsigned mode=0;mode<3;mode++){
        setup();
        XRing table[32]={0};
        table[7].p=rx;table[8].p=tx;
        disk.extra=table;disk.output=output;disk.speed=3;hc.stride=32;
        unsigned add=0;
        assert(usb_host_stage(&disk,&add,first,sizeof first,0)==7);
        assert(!usb_host_stage(&disk,&add,first,sizeof first,0));
        assert(usb_host_stage(&disk,&add,second,sizeof second,0)==8);
        assert(add==both&&!disk.extra_mask&&!usb_host_dci(&disk,7)&&!hc.command.tail);
        if(mode==2)io_park=timeout;
        else event(0,(UINTN)commands[0],33,1,0,(mode?8u:1u)<<24);
        assert(usb_host_commit(&disk,add)==!mode&&hc.command.tail==1);
        assert(u32le(input+4)==(1|both));
        if(mode==2){
            assert(disk.retiring&&disk.extra_mask==both&&hc.command_fault);
            assert(table[7].p==rx&&table[8].p==tx);
            io_park=NULL;
            continue;
        }
        if(!mode){
            assert(disk.extra_mask==both&&usb_host_dci(&disk,7)==table+7);
            assert(channel_begin(&table[8].channel,1));
            assert(!usb_host_drop(&disk,both)&&hc.command.tail==1&&table[7].kind);
            channel_quiesce(&table[8].channel);
            memset(output,0,sizeof output);
            event(0,(UINTN)commands[1],33,1,0,1u<<24);
            assert(usb_host_drop(&disk,both)&&hc.command.tail==2);
            assert(u32le(input)==both&&u32le(input+4)==1&&u32le(input+32)>>27==4);
        }
        assert(!disk.retiring&&!disk.extra_mask&&!table[7].p&&!table[8].p);
    }
    setup();hc.stride=32;
    disk.rx.ep=0;
    xcontext(&disk,0);
    xendpoint(&disk,&disk.rx,17,X_ISO_IN,192,3);
    event(0,(UINTN)commands[0],33,1,0,8u<<24);
    assert(!xcommit_endpoints(&disk)&&!disk.rx.ep&&!disk.rx.kind&&disk.tx.ep==4);
    assert(xcontext(&disk,0)[0]>>27==4);
    puts("PASS grouped endpoint add/drop, busy peer, refused configuration and DMA quarantine");
}
static void late_registration(void){
    setup();disk.speed=1;disk.vid=0x1d50;disk.pid=0x1234;
    const UINT8 descriptor[]={9,2,32,0,1,1,0,128,50,9,4,0,0,2,255,0,0,0,
                              7,5,129,2,64,0,0,7,5,2,2,64,0,0};
    memcpy(data,descriptor,sizeof descriptor);
    data[27]=129;
    assert(!discover(&disk,sizeof descriptor)&&disk.cls!=USB_EXTERNAL);
    data[27]=2;
    assert(!discover(&disk,sizeof descriptor)&&disk.cls==USB_EXTERNAL);
    UsbClass d={.id=0x12341d50,.event=class_event,.name="Test class"};
    assert(usb_class_register(&d)&&disk.class_due&&hc.due);
    // Both endpoints share one Configure Endpoint command after SET_CONFIGURATION.
    UsbBinding binding={0};disk.external=&binding;
    static XRing extra[32];
    static XTrb ctrl[256];
    hc.stride=32;disk.output=output;disk.extra=extra;
    disk.ep0=(XRing){.p=ctrl,.ep=1,.cycle=1};
    extra[3].p=rx;extra[4].p=tx;
    disk.rx=disk.tx=(XRing){0};
    event(0,(UINTN)ctrl[1],32,1,1,1u<<24);
    event(1,(UINTN)commands[0],33,1,0,1u<<24);
    assert(usb_class_probe(&disk)&&class_events[USB_CLASS_ATTACH]==1);
    UsbInfo info=usb_slot_info(&disk,0);
    assert(info.ready&&info.driver==d.name);
    binding.allocate=test_page;
    assert(hc.head==2&&hc.command.tail==1&&u32le(input+4)==25&&disk.extra_mask==24&&d.bound->endpoint[4].kind==USB_PIPE_BULK);
    assert(!usb_class_submit(d.bound,129,65537,0,NULL)&&usb_class_submit(d.bound,129,64,1,NULL));
    xtransfer_event(&hc,extra[3].active,1,3,13,7);
    assert(!usb_dispatch(&host_returns)&&class_events[USB_CLASS_DONE]==1);
    assert(usb_class_submit(d.bound,129,64,1,NULL));
    usb_class_unregister(&d);
    assert(!d.bound&&class_events[USB_CLASS_DETACH]==1);
    info=usb_slot_info(&disk,0);
    assert(!info.driver&&!info.ready);
    xtransfer_event(&hc,extra[3].active,1,3,13,7);
    assert(!usb_dispatch(&host_returns)&&class_events[USB_CLASS_DONE]==1);
    assert(usb_class_register(&d)&&usb_class_probe(&disk));
    assert(usb_class_submit(d.bound,129,64,1,NULL));
    usb_class_unregister(&d);
    output[3*32]=1;
    event(0,(UINTN)commands[1],33,1,0,1u<<24);
    event(1,(UINTN)commands[2],33,1,0,1u<<24);
    assert(usb_class_register(&d)&&!usb_class_probe(&disk)&&!d.bound);
    assert(!usb_dispatch(&host_returns)&&class_events[USB_CLASS_DONE]==1);
    assert(usb_class_probe(&disk)&&class_events[USB_CLASS_ATTACH]==3);
    usb_class_unregister(&d);
    puts("PASS USB class late attach, active unload, cancellation, rebind and stale completion");
}
static unsigned delivered[16],lengths[16],results[16];
static void stream_event(UsbClass *d,unsigned event){
    if(event!=USB_CLASS_DONE)return;
    UsbJob *j=d->bound->completed;
    assert(j&&j->tag<16&&!delivered[j->tag]);
    delivered[j->tag]=1;
    lengths[j->tag]=j->request.actual;
    results[j->tag]=j->request.result;
}
static void superspeed(void){
    setup();
    UINT8 cfg[]={9,2,75,0,2,1,0,128,50,
        9,4,0,0,2,255,0,0,0,
        7,5,129,3,64,0,1,6,48,0,0,64,0,
        7,5,130,2,0,4,0,6,48,15,0,0,0,
        9,4,1,0,0,255,0,0,0,
        9,4,1,1,1,255,0,0,0,
        7,5,131,1,0,4,1,6,48,15,2,0,192};
    UsbConfig parsed;
    UsbEndpointPlan plan;
    assert(usb_parse_config(&parsed,cfg,sizeof cfg,4,0)&&usb_parse_config(&parsed,cfg,sizeof cfg,5,0));
    assert(usb_endpoint_plan(&plan,cfg+62,13,4,1)&&plan.payload==49152&&plan.mult==2);
    disk.speed=4;hc.stride=32;
    xendpoint_plan(&disk,&disk.rx,7,X_ISO_IN,plan);
    assert(usb_host_post(&disk.rx,data,1,0));
    UsbBinding b={.owner=&disk,.allocate=test_page};
    const unsigned sizes[]={4032,4033,4096,4097,16385,49152,65535,65536};
    for(unsigned i=0;i<sizeof sizes/sizeof *sizes;i++){
        UsbJob *j=usb_job_get(&b,sizes[i]);
        assert(j&&usb_host_span(j->request.data,sizes[i]));
        memset(j->request.data,17,sizes[i]);
        if(sizes[i]==49152){
            assert(usb_host_post(&disk.rx,j->request.data,49152,0));
            assert(((rx[1][3]>>7)&3)==2&&((rx[1][3]>>16)&15)==15);
        }
        usb_job_put(&b,j);
    }
    assert(!usb_job_get(&b,65537));
    cfg[72]=3;assert(!usb_parse_config(&parsed,cfg,sizeof cfg,4,0));
    cfg[72]=2;cfg[71]=14;assert(!usb_parse_config(&parsed,cfg,sizeof cfg,4,0));
    cfg[71]=15;cfg[70]=49;assert(!usb_parse_config(&parsed,cfg,sizeof cfg,5,0));
    cfg[70]=48;cfg[26]=0;assert(!usb_parse_config(&parsed,cfg,sizeof cfg,4,0));
    puts("PASS SuperSpeed companions, burst accounting, aligned 64 KiB transfers and rejection cases");
}
static void sibling_done(UsbTransfer *t,enum UsbDeviceEvent result,unsigned bytes){
    assert(result==USB_DEV_ERROR&&!bytes&&!t->queued);
    *(int *)t->context=1;
}
static void mixed(void){
    setup();
    static UINT8 tree[]={9,2,57,0,3,1,0,128,50,
        9,4,0,0,1,3,1,1,0,7,5,129,3,8,0,1,
        9,4,1,0,1,255,0,0,0,7,5,130,2,0,2,0,
        9,4,2,0,1,255,0,0,0,7,5,131,3,64,0,1};
    UsbConfig cfg;
    assert(usb_parse_config(&cfg,tree,sizeof tree,3,0)&&cfg.count==1);
    static XTrb key[256],other[256];
    static XRing table[32];
    UsbBinding b={0};
    disk.speed=3;disk.vid=0x1234;disk.pid=0x5678;disk.cls=USB_HID;
    disk.tree=tree;disk.available=cfg.interfaces;usb_claim(&disk.available,0);
    disk.protocol=1;disk.packet=8;disk.in=3;
    disk.rx=(XRing){.p=key,.ep=3,.payload=8,.kind=USB_PIPE_INTERRUPT,.cycle=1};
    disk.tx=(XRing){0};disk.external=&b;disk.extra=table;disk.output=output;hc.stride=32;
    table[5].p=tx;table[7].p=other;
    UsbClass d={.id=usb_class_id(&disk),.event=stream_event};
    assert(usb_class_register(&d)&&disk.class_due);
    xinput_post(&disk);
    event(0,(UINTN)commands[0],33,1,0,1u<<24);
    assert(usb_class_probe(&disk)&&b.shared&&b.mask==160&&!disk.ep0.tail);
    assert(hc.command.tail==1&&u32le(input+4)==161);
    b.allocate=test_page;
    assert(!usb_class_service(&b,USB_ALTERNATE,(UsbSetup){1,11,0,0,0},1,NULL));
    assert(!usb_class_service(&b,USB_CONTROL,(UsbSetup){0x21,11,1,0,0},1,NULL));
    assert(!usb_class_service(&b,USB_CONTROL,(UsbSetup){0x42,0,0,129,0},1,NULL));
    assert(!usb_class_service(&b,USB_CONTROL,(UsbSetup){0xc0,7,0,0,4},1,NULL));
    assert(!usb_class_submit(&b,129,8,0,NULL));
    UsbTransfer borrowed={.data=data,.bytes=8,.done=sibling_done};
    assert(!usb_host_pipe(&disk,131,0,8).queue&&!usb_host_enqueue(&disk,131,&borrowed)&&!borrowed.queued);
    assert(usb_class_submit(&b,130,65536,0,NULL)&&usb_class_submit(&b,131,64,1,NULL));
    UINT64 first=disk.key_pending;
    memset(data+KEY_DATA,0,8);
    xtransfer_event(&hc,table[7].active,1,7,1,0);
    xtransfer_event(&hc,first,1,3,1,0);
    xtransfer_event(&hc,table[5].active,1,5,1,0);
    assert(!usb_dispatch(&host_returns)&&!b.pending&&lengths[0]==65536&&lengths[1]==64);
    assert(first&&disk.key_pending&&disk.key_pending!=first);
    // A different queue on this slot follows its own completion policy.
    // A stall must reach the owner even while a module is attached.
    disk.tx=(XRing){.p=rx,.ep=8,.kind=USB_PIPE_INTERRUPT,.payload=8,.cycle=1};
    int done=0;
    UsbTransfer sibling={.data=data,.bytes=8,.done=sibling_done,.context=&done};
    assert(usb_host_enqueue(&disk,4,&sibling));
    xtransfer_event(&hc,disk.tx.active,1,8,6,0);
    assert(!disk.tx.fault&&!disk.tx.active&&sibling.result==USB_DEV_ERROR);
    assert(!usb_dispatch(&host_returns)&&done);
    usb_class_unregister(&d);
    assert(disk.ready&&disk.key_pending&&channel_pending(&disk.rx.channel)==1);
    memset(delivered,0,sizeof delivered);
    puts("PASS one receiver with keyboard, vendor interrupt and 64 KiB bulk active during class attach and unload");
}
static void periodic_class(void){
    setup();disk.speed=3;disk.vid=0x1d50;disk.pid=0x1235;
    const UINT8 cfg[]={9,2,64,0,2,1,0,128,50,
        9,4,0,0,2,255,0,0,0,7,5,129,3,64,0,1,7,5,130,2,0,2,0,
        9,4,1,0,0,255,0,0,0,
        9,4,1,1,2,255,0,0,0,7,5,131,1,0,20,1,7,5,4,9,192,0,4};
    memcpy(data,cfg,sizeof cfg);
    UsbConfig parsed;assert(usb_parse_config(&parsed,data,sizeof cfg,3,0));
    data[52]=129;assert(!usb_parse_config(&parsed,data,sizeof cfg,3,0));data[52]=131;
    data[56]=0;assert(!usb_parse_config(&parsed,data,sizeof cfg,3,0));data[56]=1;
    UsbBinding b={0};
    UsbClass d={.id=usb_class_id(&disk),.event=stream_event};
    static XRing extra[32];
    static XTrb ctrl[256],capture[256],play[256];
    hc.stride=32;disk.output=output;disk.extra=extra;disk.external=&b;
    disk.ep0=(XRing){.p=ctrl,.ep=1,.cycle=1};
    extra[3].p=rx;extra[5].p=tx;extra[7].p=capture;extra[8].p=play;
    disk.rx=disk.tx=(XRing){0};
    assert(usb_class_register(&d));
    event(0,(UINTN)ctrl[1],32,1,1,1u<<24);
    event(1,(UINTN)commands[0],33,1,0,1u<<24);
    assert(discover(&disk,sizeof cfg)&&d.bound==&b&&b.mask==40);
    b.allocate=test_page;
    extra[3].tail=X_RING_DATA-1;
    assert(usb_class_submit(&b,129,64,1,NULL)&&usb_class_submit(&b,129,64,2,NULL));
    assert(channel_pending(&extra[3].channel)==2&&extra[3].tail==1);
    assert(usb_class_submit(&b,130,512,3,NULL));
    assert(usb_class_service(&b,USB_ALTERNATE,(UsbSetup){1,11,1,1,0},4,NULL));
    event(0,(UINTN)commands[1],33,1,0,1u<<24);
    event(1,(UINTN)ctrl[3],32,1,1,1u<<24);
    assert(usb_class_probe(&disk)&&delivered[4]&&results[4]==USB_DEV_COMPLETE);
    assert(hc.command.tail==2&&u32le(input+4)==(1|128|256));
    assert(b.alt[1]==1&&b.mask==(40|128|256)&&extra[7].payload==3072);
    assert(!usb_class_submit(&b,131,64,5,NULL));
    assert(usb_class_submit(&b,131,3072,5,NULL)&&usb_class_submit(&b,131,3072,6,NULL));
    assert(usb_class_submit(&b,4,192,7,data));
    assert(channel_pending(&extra[7].channel)==2&&((capture[1][3]>>10)&63)==5);
    assert(!usb_class_service(&b,USB_CONTROL,(UsbSetup){0,9,1,0,0},8,NULL));
    assert(usb_class_service(&b,USB_CONTROL,(UsbSetup){0xc0,8,0,0,16},8,NULL));
    event(0,(UINTN)ctrl[5],32,1,1,(13u<<24)|7);
    event(1,(UINTN)ctrl[6],32,1,1,1u<<24);
    assert(usb_class_probe(&disk)&&delivered[8]&&lengths[8]==9);
    xtransfer_event(&hc,extra[7].active,1,7,13,1024);
    xtransfer_event(&hc,extra[3].active,1,3,1,0);
    assert(extra[3].active==(UINTN)rx[0]&&extra[7].active==(UINTN)capture[1]);
    xtransfer_event(&hc,extra[8].active,1,8,1,0);
    xtransfer_event(&hc,extra[3].active,1,3,13,2);
    xtransfer_event(&hc,extra[5].active,1,5,1,0);
    xtransfer_event(&hc,extra[7].active,1,7,1,0);
    assert(!usb_dispatch(&host_returns)&&!b.pending);
    assert(lengths[1]==64&&lengths[2]==62&&lengths[3]==512);
    assert(lengths[5]==2048&&lengths[6]==3072&&lengths[7]==192);
    assert(usb_class_submit(&b,131,3072,9,NULL)&&usb_class_submit(&b,131,3072,10,NULL));
    xtransfer_event(&hc,extra[7].active,1,7,23,0);
    assert(extra[7].fault&&!delivered[9]&&!usb_dispatch(&host_returns));
    output[7*32]=1;
    event(0,(UINTN)commands[2],33,1,0,1u<<24);
    event(1,(UINTN)commands[3],33,1,0,1u<<24);
    assert(usb_class_probe(&disk)&&!usb_dispatch(&host_returns)&&!b.pending);
    assert(results[9]==USB_DEV_ERROR&&results[10]==USB_DEV_CANCELLED);
    assert(usb_class_submit(&b,129,64,11,NULL)&&usb_class_submit(&b,129,64,12,NULL));
    assert(usb_class_service(&b,USB_CANCEL,(UsbSetup){.index=129},13,NULL));
    assert(!usb_class_submit(&b,129,64,14,NULL));
    output[3*32]=1;
    event(0,(UINTN)commands[4],33,1,0,1u<<24);
    event(1,(UINTN)commands[5],33,1,0,1u<<24);
    assert(usb_class_probe(&disk)&&results[13]==USB_DEV_COMPLETE);
    assert(!usb_dispatch(&host_returns)&&!b.pending);
    assert(results[11]==USB_DEV_CANCELLED&&results[12]==USB_DEV_CANCELLED);
    assert(usb_class_submit(&b,131,3072,14,NULL));
    assert(usb_class_service(&b,USB_ALTERNATE,(UsbSetup){1,11,0,1,0},15,NULL));
    assert(usb_class_probe(&disk)&&results[15]==USB_DEV_ERROR&&b.alt[1]==1);
    xtransfer_event(&hc,extra[7].active,1,7,1,0);
    assert(!usb_dispatch(&host_returns)&&!b.pending&&lengths[14]==3072);
    // A stalled bulk pipe needs CLEAR_FEATURE on the device before the
    // controller reset and dequeue update. The same pipe then accepts I/O.
    assert(usb_class_submit(&b,130,512,0,NULL));
    xtransfer_event(&hc,extra[5].active,1,5,6,0);
    assert(extra[5].fault==6&&!delivered[0]);
    event(0,(UINTN)ctrl[8],32,1,1,1u<<24);
    event(1,(UINTN)commands[6],33,1,0,1u<<24);
    event(2,(UINTN)commands[7],33,1,0,1u<<24);
    assert(usb_class_probe(&disk)&&!usb_dispatch(&host_returns)&&!extra[5].fault);
    assert(results[0]==USB_DEV_ERROR&&ctrl[7][0]==0x102&&ctrl[7][1]==130);
    assert((commands[6][3]>>10&63)==X_RESET_EP&&(commands[7][3]>>10&63)==X_SET_DEQUEUE);
    delivered[0]=0;
    assert(usb_class_submit(&b,130,512,0,NULL));
    xtransfer_event(&hc,extra[5].active,1,5,1,0);
    assert(!usb_dispatch(&host_returns)&&!b.pending&&results[0]==USB_DEV_COMPLETE&&lengths[0]==512);
    // A halted interrupt endpoint preserves its first TD and the TD behind it.
    XRing *pipe=extra+3;
    delivered[1]=delivered[2]=0;
    assert(usb_class_submit(&b,129,64,1,NULL)&&usb_class_submit(&b,129,64,2,NULL));
    UINT64 first=pipe->active;
    unsigned ticket=channel_ticket(&pipe->channel),tail=pipe->tail;
    output[3*32]=2;
    xtransfer_event(&hc,first,1,3,4,64);
    assert(pipe->fault==4&&!usb_dispatch(&host_returns)&&b.pending==2);
    event(0,(UINTN)commands[8],33,1,0,1u<<24);
    assert(usb_class_probe(&disk)&&!pipe->fault&&pipe->retries==1);
    assert((commands[8][3]>>10&63)==X_RESET_EP&&(commands[8][3]&(1u<<9)));
    assert(channel_ticket(&pipe->channel)==ticket&&channel_pending(&pipe->channel)==2);
    assert(first==pipe->active&&tail==pipe->tail&&!delivered[1]);
    xtransfer_event(&hc,first,1,3,13,7);
    xtransfer_event(&hc,pipe->active,1,3,1,0);
    assert(!usb_dispatch(&host_returns)&&!b.pending&&!pipe->retries);
    assert(lengths[1]==57&&lengths[2]==64);
    // A persistent transaction fault must terminate and return both buffers once.
    delivered[1]=delivered[2]=0;
    assert(usb_class_submit(&b,129,64,1,NULL)&&usb_class_submit(&b,129,64,2,NULL));
    for(unsigned i=0;i<4;i++){
        xtransfer_event(&hc,pipe->active,1,3,4,64);
        event(0,(UINTN)commands[9+i],33,1,0,1u<<24);
        if(i==3)event(1,(UINTN)commands[13],33,1,0,1u<<24);
        assert(usb_class_probe(&disk));
    }
    assert(!usb_dispatch(&host_returns)&&!b.pending&&!pipe->retries);
    assert(results[1]==USB_DEV_ERROR&&results[2]==USB_DEV_CANCELLED&&disk.diag==4);
    usb_class_unregister(&d);
    puts("PASS composite USB, concurrent bulk, interrupt wrap, EP0 short, ISO duplex and stop-before-return");
}
static void queued_host(void){
    setup();hc.stride=32;disk.output=output;returned=0;
    disk.rx.tail=X_RING_DATA-1;
    UsbTransfer req[3];
    for(unsigned i=0;i<3;i++){
        req[i]=(UsbTransfer){.data=data+i*64,.bytes=64,.done=bulk_done};
        assert(usb_host_enqueue(&disk,0x81,req+i));
        assert(!usb_host_enqueue(&disk,0x81,req+i));
    }
    assert(disk.rx.active==(UINTN)rx[X_RING_DATA-1]&&channel_pending(&disk.rx.channel)==1);
    xtransfer_event(&hc,disk.rx.active,1,3,13,7);
    assert(!returned&&disk.rx.active==(UINTN)rx[0]&&disk.rx.queue.head==req+1);
    output[3*32]=1;
    event(0,(UINTN)commands[0],33,1,0,1u<<24);
    event(1,(UINTN)commands[1],33,1,0,1u<<24);
    assert(usb_host_cancel(&disk,0x81)&&!channel_busy(&disk.rx.channel));
    assert(!returned&&!disk.rx.active&&usb_host_callbacks(&disk));
    assert(!usb_dispatch(&host_returns)&&returned==3&&!usb_host_callbacks(&disk));
    puts("PASS queued host bulk, ring wrap, short IN and ordered cancellation");
}
static void endpoints(void){
    setup();hc.stride=32;disk.output=output;
    // EP0: setup crosses the link, then the data stage stalls. A
    // preceding short-packet report must not complete the request.
    disk.ep0=(XRing){.p=rx,.tail=254,.cycle=1,.ep=1};
    output[32]=2;
    event(0,(UINTN)rx[0],32,1,1,13u<<24);
    event(1,(UINTN)rx[0],32,1,1,6u<<24);
    event(2,(UINTN)commands[0],33,1,0,1u<<24);
    event(3,(UINTN)commands[1],33,1,0,1u<<24);
    assert(!xctrl(&disk,0x680,0x100,0,18)&&hc.code==6&&!disk.retiring);
    assert(hc.head==4&&!channel_busy(&disk.ep0.channel));
    assert((commands[0][3]>>10&63)==X_RESET_EP&&(commands[1][3]>>10&63)==X_SET_DEQUEUE);
    assert(commands[1][0]==(UINT32)(UINTN)rx[2]);
    // Stop Endpoint may emit a stopped event before its completion.
    // Keep slices fenced until the subsequent Configure Endpoint succeeds.
    setup();hc.stride=32;disk.output=output;
    disk.rx.ep=7;disk.rx.kind=USB_PIPE_ISO;output[7*32]=1;
    IsoPipe pipe={.ring=&disk.rx,.ep=7,.dma=data,.configured=1};
    iso_layout(&pipe,96);
    iso_post(&pipe,0,96);iso_post(&pipe,1,96);
    EngineChannel *c=&disk.rx.channel;
    assert(channel_pending(c)==2);
    data[0]=42;
    assert(pipe.stream.posted[0]);
    event(0,(UINTN)pipe.ring->p[pipe.stream.posted[0]-1],32,1,7,26u<<24);
    event(1,(UINTN)commands[0],33,2,0,1u<<24);
    event(2,(UINTN)commands[0],33,1,0,1u<<24);
    event(3,(UINTN)commands[1],33,1,0,1u<<24);
    assert(iso_close(&disk,&pipe)&&hc.head==4&&!channel_busy(c)&&!data[0]);
    assert((commands[0][3]>>10&63)==X_STOP_EP&&(commands[0][3]>>16&31)==7);
    assert((commands[1][3]>>10&63)==12&&!pipe.configured);
    pipe.configured=1;disk.rx.ep=7;disk.rx.kind=USB_PIPE_ISO;
    iso_post(&pipe,2,96);data[0]=42;
    event(0,(UINTN)commands[2],33,1,0,1u<<24);
    event(1,(UINTN)commands[3],33,1,0,19u<<24);
    assert(!iso_close(&disk,&pipe)&&channel_draining(c)&&data[0]==42);
    assert(!xring(disk.host,&disk.rx)&&pipe.fault);
    puts("PASS EP0 data stall at wrap, ISO stop and drop, failed drop retains DMA");
}
int ws_usb_mount(unsigned i){
    assert(!i&&!usb_disk[i]&&usb_capacity(i)==16);
    executing=NULL;
    assert(!usb_capacity(i)&&!usb_can_write(i));
    executing=&hc.task;
    return 1;
}
void ws_usb_remove(unsigned i){(void)i;assert(0);}
static unsigned closes,allow_eject;
void ws_end(void){closes++;}
int ws_usb_eject(unsigned i){
    assert(!usb_eject(i)&&disk.users==1&&!io_locked(&disk.serial));
    if(allow_eject)return 1;
    retire_branch(&hc,1,0);
    assert(!xpick(&hc,ticks()));
    return 1;
}
static void drives(void){
    XHost hosts[2]={hc,{0}};
    peer.host=hosts+1;
    hosts[0].used=1;
    xhosts=hosts;xhost_count=2;
    disk.storage_probe=1;
    assert(xmount_index(&peer)==1);
    disk.retiring=1;
    assert(!xmount_index(&peer));
    usb_mounting[0]=&disk;
    assert(xmount_index(&peer)==1);
    usb_mounting[0]=NULL;
    setup();
}
static void startup(void){
    static UINT8 pages[(2*IO_STACK_PAGES+1)*4096] __attribute__((aligned(4096)));
    assert(pages_add((UINTN)pages,sizeof pages/4096));
    xhost_count=0;xhosts=NULL;
    devices[0].class_rev=devices[2].class_rev=0x0c033000;
    device_count=3;
    pci_index();drivers_attach_usb();
    assert(xhost_count==2&&usb_starting==2&&!usb_idle()&&io_work==&xhosts->task.work);
    for(unsigned i=0;i<2;i++){
        XHost *c=xhosts+i;
        assert(xhost_for(devices+2*i)==c&&!xhost_for(devices+1));
        assert(c->state==X_DISCOVERED&&c->dev==devices+2*i&&c->task.run&&!c->events);
    }
    io_advance(&(Engine){0,100});
    for(unsigned i=0;i<2;i++)
        assert(xhosts[i].task.work.result==IO_DONE&&!xhosts[i].task.run&&!xhosts[i].events);
    assert(!usb_starting&&!io_work&&!executing&&usb_idle());
}
static UINT32 halt_regs[5][2];
static int halt_wait(IoRequest *r){
    ProbeWait *w=r->ctx;
    assert(!pass++&&r->step==probe_step&&w->probe==usb_halt_probe&&r->cap==ticks_ms(1));
    assert(usb_closing&&!usb_more&&!repeat_due);
    assert(xhosts[0].state==0&&xhosts[1].state==X_HALT_FAILED);
    assert(xhosts[2].state==X_HALTING&&xhosts[3].state==X_HALTING);
    for(unsigned i=0;i<4;i++){
        assert(!halt_regs[i][0]);
        halt_regs[i][0]=77; // Neither a recheck nor a second shutdown may write RUN again.
    }
    assert(halt_regs[4][0]==5&&xhosts[4].state==3);
    Engine e={w->end-1,r->cap};
    assert(io_resume(r,&e)==IO_PENDING&&e.delay==1);
    halt_regs[2][1]=1; // Completion exactly at the deadline beats timeout.
    e.now=w->end;
    return io_resume(r,&e);
}
static void shutdown_hosts(void){
    XHost hosts[5]={0};
    xhosts=hosts;xhost_count=5;
    for(unsigned i=0;i<5;i++){
        halt_regs[i][0]=5;
        hosts[i]=(XHost){.state=X_RUNNING,.op=(void *)halt_regs[i],.events=events};
    }
    halt_regs[0][1]=1;
    halt_regs[1][1]=~0u;
    hosts[4].state=3;
    hosts[3].slots_used=slots;hosts[3].used=2;
    assert(channel_begin(&disk.rx.channel,0)&&channel_begin(&hosts[2].command.channel,99));
    usb_more=repeat_due=1;
    io_park=halt_wait;pass=0;
    usb_quiesce();
    assert(pass==1&&hosts[2].state==0&&hosts[3].state==X_HALT_FAILED);
    assert(!channel_busy(&hosts[2].command.channel)&&channel_draining(&disk.rx.channel)&&!xpin(&disk));
    assert(hosts[3].slots_used[0]==&disk&&disk.data==data&&hosts[3].events==events);
    usb_quiesce();
    for(unsigned i=0;i<4;i++)assert(halt_regs[i][0]==77);
    xhosts=NULL;xhost_count=0;
    puts("PASS xHCI parallel halt, one deadline, absent and stuck hosts retain DMA");
}
static void inventory_hosts(void){
    XSlot a={.port=1},b={.port=1,.pid=42},*left[]={&a},*right[]={&b};
    XHost hosts[]={{.controller=0,.slots_used=left,.used=1},
                   {.controller=1,.slots_used=right,.used=1}};
    xhosts=hosts;xhost_count=2;hw_tree.board=2;
    hw_usb_index();
    assert(hw_tree.used==2);
    unsigned ref=hw_tree.port[1].ref;
    hosts[0].used=0;
    assert(hw_usb(ref).pid==42&&!hw_usb(hw_tree.port[0].ref).port);
    b.port=2;assert(!port_read(1).port);
    b.retiring=1;assert(!hw_usb(ref).port);
    xhosts=NULL;xhost_count=0;
    puts("PASS independent host indices, stale paths and retiring USB slots");
}
static void parked_rings(void){
    setup();
    IoWork a={0},b={0};
    assert(channel_begin(&disk.rx.channel,500)&&channel_begin(&disk.tx.channel,600));
    XCompletion rx=xcompletion(&hc,&disk.rx,0x120,NULL),tx=xcompletion(&hc,&disk.tx,0x220,NULL);
    rx.device=tx.device=&disk;
    disk.rx.wait=&rx;disk.tx.wait=&tx;
    assert(io_submit(&a,xirq_step,&rx,&disk.rx)&&io_submit(&b,xirq_step,&tx,&disk.tx));
    io_advance(&(Engine){100,1000});
    assert(rx.wake==&a&&tx.wake==&b&&!io_work);
    event(0,0x220,32,1,4,1u<<24);
    usb_irqs++;usb_progress(NULL,0);
    assert(io_work==&b&&!b.next&&rx.wake==&a&&!tx.wake);
    io_advance(&(Engine){200,1000});
    assert(b.result==IO_DONE&&!a.result&&rx.wake==&a);
    disk.tx.wait=NULL;
    retire_branch(&hc,1,0);
    io_advance(&(Engine){201,1000});
    assert(a.result==IO_FAILED&&!rx.wake&&!io_live());
    disk.rx.wait=NULL;
    puts("PASS only completed xHCI ring wakes, unplug cancels parked peer");
}
int main(void){
    parked_rings();
    hz=3000000000ULL;
    pool_test();
    endpoint_batch();
    late_registration();
    superspeed();
    mixed();
    periodic_class();
    queued_host();
    endpoints();
    interrupt_waits();
    setup();io_park=nested;
    unsigned left=0;
    assert(channel_begin(&disk.rx.channel,ticks()+hz));
    assert(xtransfer(&disk,&disk.rx,0x120,&left)==13&&left==7&&pass==2&&usb_idle());
    drives();io_park=bot;executing=&hc.task;
    xmount(&disk);
    executing=NULL;
    UINT8 dst[9*512];
    assert(usb_disk[0]==&disk&&!usb_mounting[0]&&usb_blocks(0,0,9,dst));
    assert(usb_idle()&&!io_locked(&disk.serial)&&pass==6);
    for(unsigned i=0;i<sizeof dst;i++)assert(dst[i]==1+i/4096);
    io_park=removed;
    assert(!usb_blocks(0,0,1,dst)&&!usb_blocks(0,0,1,dst)&&disk.tag==3);
    assert(usb_idle()&&hc.due&&xpick(&hc,ticks())==1&&!peer.retiring);
    setup();
    assert(!usb_flush_all()&&closes==1&&usb_disk[0]==&disk&&usb_idle()&&hc.due);
    assert(!usb_closing&&hc.state==X_RUNNING);
    setup();allow_eject=usb_closing=1; // power_service closes topology before the final flush.
    assert(usb_flush_all()&&closes==2&&!usb_disk[0]&&disk.ejected&&usb_idle());
    assert(usb_closing&&hc.state==X_RUNNING);
    usb_closing=0;
    setup();io_park=timeout;
    assert(!xcommit_endpoints(&disk)&&hc.command_fault&&disk.retiring);
    assert(channel_draining(&hc.command.channel));
    assert(!xcmd(&hc,10,1,0,NULL)&&hc.command.tail==1&&usb_idle());
    startup();
    shutdown_hosts();
    inventory_hosts();
    puts("PASS xHCI queued startup, completion routing, parked BOT transfers, private mount, removal and quarantine");
}
