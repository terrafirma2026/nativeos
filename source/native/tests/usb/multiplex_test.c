// In-memory xHCI events. Inject independent work while a caller is parked.
#include <assert.h>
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
    hc=(XHost){.state=X_RUNNING,.cycle=1,.events=events,.intr=(void*)regs,
               .db=(void*)db,.used=2,.slots_used=slots,.command={commands,0,1}};
    xhosts=&hc;xhost_count=1;
    slots[0]=&disk;slots[1]=&peer;
    disk=(XSlot){.host=&hc,.slot=1,.port=1,.ready=1,.cls=USB_STORAGE,
                 .capacity=8192,.sector_size=512,.writable=1,.data=data,.input=input,
                 .rx={.p=rx,.cycle=1,.ep=3,.kind=USB_PIPE_BULK,.payload=64},
                 .tx={.p=tx,.cycle=1,.ep=4,.kind=USB_PIPE_BULK,.payload=64},.in=3,.out=4};
    peer=(XSlot){.host=&hc,.slot=2,.port=2,.ready=1};
    pass=io_again=0;
    assert(usb_idle());
}
static void event(unsigned n,UINT64 ptr,unsigned type,unsigned slot,unsigned ep,unsigned status){
    volatile UINT32 *p=hc.events[hc.head+n];
    p[0]=ptr;p[1]=ptr>>32;p[2]=status;p[3]=(slot<<24)|(ep<<16)|(type<<10)|1;
}
static int resume(IoRequest *r){
    assert(!r->owner&&r->step==probe_step);
    Engine e={ticks(),r->cap};
    return io_resume(r,&e);
}
static int nested(IoRequest *r){
    assert(!usb_idle());
    if(!pass++){
        unsigned id=0;
        assert(xcmd(&hc,9,0,0,&id)&&id==7);
        assert(hc.waits&&!hc.waits->next);
    }else{
        assert(pass==2&&hc.waits->next&&io_locked(&hc.command_lock));
        event(0,0x120,33,1,0,1u<<24); // Same address, wrong event type.
        event(1,0x120,32,2,3,1u<<24); // Wrong slot.
        event(2,0x120,32,1,4,1u<<24); // Wrong endpoint.
        event(3,0x120,32,1,3,1u<<24);
        events[hc.head+3][3]|=4; // Event data, not a TRB address.
        event(4,0x120,32,1,3,(13u<<24)|7);
        event(5,0x120,32,1,3,1u<<24); // Duplicate completion.
        event(6,(UINTN)commands[0],33,7,0,1u<<24);
        usb_progress(NULL);
        assert(hc.head==7&&io_again&&!channel_busy(&hc.command.channel)&&!channel_busy(&disk.rx.channel));
    }
    return resume(r);
}
static int bot(IoRequest *r){
    XCompletion *w=hc.waits;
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
    event(0,w->target,32,1,w->ep,1u<<24);
    usb_progress(NULL);
    return resume(r);
}
static int removed(IoRequest *r){
    XCompletion *w=hc.waits;
    assert(w&&w->device==&disk&&disk.users==1);
    retire_branch(&hc,1,0);
    assert(!xpin(&disk)&&!xpick(&hc,ticks())&&!hc.due);
    peer.probe_due=1;
    assert(xpick(&hc,ticks())==2);
    peer.probe_due=0;hc.due=0;
    assert(channel_draining(&w->ring->channel));
    event(0,w->target,32,1,w->ep,(1u<<24)|12);
    unsigned head=hc.head;
    assert(resume(r)==IO_FAILED&&hc.head==head);
    usb_progress(NULL);
    assert(hc.head==head+1&&w->result==IO_FAILED&&!*w->residual);
    EngineChannel *c=&w->ring->channel;
    assert(!channel_pending(c)&&!channel_begin(c,0));
    return IO_FAILED;
}
static int timeout(IoRequest *r){
    Engine e={((ProbeWait *)r->ctx)->end,r->cap};
    return io_resume(r,&e);
}
static unsigned returned;
static void bulk_done(UsbTransfer *r,enum UsbDeviceEvent result,unsigned bytes){
    assert(!r->queued&&!r->next&&r->data==data+returned*64);
    assert(result==(returned?USB_DEV_CANCELLED:USB_DEV_COMPLETE));
    assert(bytes==(returned?0u:57u));
    returned++;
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
    xinput_event(&hc,disk.rx.active,1,3,13,7);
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
    assert(iso_close(&disk,&pipe,0)&&hc.head==4&&!channel_busy(c)&&!data[0]);
    assert((commands[0][3]>>10&63)==X_STOP_EP&&(commands[0][3]>>16&31)==7);
    assert((commands[1][3]>>10&63)==12&&!pipe.configured);
    pipe.configured=1;disk.rx.ep=7;disk.rx.kind=USB_PIPE_ISO;
    iso_post(&pipe,2,96);data[0]=42;
    event(0,(UINTN)commands[2],33,1,0,1u<<24);
    event(1,(UINTN)commands[3],33,1,0,19u<<24);
    assert(!iso_close(&disk,&pipe,0)&&channel_draining(c)&&data[0]==42);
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
    usb_online(devices,device_count,0);
    assert(xhost_count==2&&usb_starting==2&&!usb_idle()&&io_work==&xhosts->task.work);
    for(unsigned i=0;i<2;i++){
        XHost *c=xhosts+i;
        assert(c->state==1&&c->dev==devices+2*i&&c->task.run&&!c->events);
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
    assert(usb_closing&&!usb_polling&&!usb_more&&!repeat_due);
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
    usb_more=usb_polling=repeat_due=1;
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
int main(void){
    hz=3000000000ULL;
    queued_host();
    endpoints();
    setup();io_park=nested;
    unsigned left=0;
    assert(channel_begin(&disk.rx.channel,ticks()+hz));
    assert(xtransfer(&disk,&disk.rx,disk.in,0x120,&left)==13&&left==7&&pass==2&&usb_idle());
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
    puts("PASS xHCI queued startup, completion routing, parked BOT transfers, private mount, removal and quarantine");
}
