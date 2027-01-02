// DWC3 peripheral register model. QEMU's DWC3 provides only the host.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "arm_fixture.h"
static struct {uintptr_t base;unsigned irq,slot,in,out;uint16_t vid,pid;uint8_t super;} d3_port={0x10000,252,1,4,4};
static struct {const char *driver;} arm_device[2];
static uint64_t now,hz=1000000;
static uint64_t arm_ticks(void){return now;}
static _Alignas(4096) uint8_t pool[65536];
static int deny,route,cable=1;
static unsigned phy_route,phy_mask,phy_status,phy_reads,drop_mask;
enum { PHY_BASE=0x30000 };
static int page_count;
static void *arm_dma_pages(unsigned slot,unsigned pages){
    assert(slot==1&&pages==1&&page_count<2);
    if(deny)return NULL;
    return page_count++?pool+61440:pool;
}
static void arm_dma_free(void *p){
    assert((p==pool+61440&&page_count==2)||(p==pool&&page_count==1));page_count--;
}
static int arm_dma_window(const void *p,uint64_t bytes){
    uintptr_t off=(uintptr_t)p-(uintptr_t)pool;
    return off<sizeof pool&&bytes<=sizeof pool-off;
}
static int gic_route(unsigned id,int on){
    if(deny)return 0;
    if(id==425)phy_route=on;
    else{assert(id==252);route=on;}
    return 1;
}
static unsigned regs[0xca00/4],producer,command,waiting;
static unsigned starts[32],updates[32],frames[32],cursor[32],epopts[32],cfg[32];
#define REG(x) regs[(x)/4]
static unsigned read32(uintptr_t a){
    if(a>=PHY_BASE){
        phy_reads++;
        switch(a-PHY_BASE){
        case 0x10:return 0;
        case 0x80:return phy_mask;
        case 0x84:return phy_status;
        case 0xc0:return cable?64:0;
        default:assert(0);
        }
    }
    assert(a>=d3_port.base&&a-d3_port.base<sizeof regs);return REG(a-d3_port.base);
}
static void write32(uintptr_t,unsigned);
#include "drivers/usb/dwc3/rk3588_vbus.h"
#include "drivers/usb/dwc3/peripheral.h"
static void write32(uintptr_t a,unsigned v){
    if(a==PHY_BASE+0x80){
        assert(phy_route&&(v>>16)==6);
        if(!drop_mask)phy_mask=v&65535;
        return;
    }
    if(a==PHY_BASE+0x88){
        assert(phy_route&&!(v&~6));phy_status&=~v;return;
    }
    unsigned off=a-d3_port.base;
    assert(off<sizeof regs);
    if(off==D3_COUNT){assert(REG(off)>=v);REG(off)-=v;return;}
    if(off==D3_CTL){
        if(v==D3_RESET){producer=0;v=0;}
        REG(D3_STATUS)=v&D3_RUN?0:D3_HALTED;
    }
    if(off>=D3_EP&&(off&15)==12){
        unsigned n=(off-D3_EP)/16,cmd=v&15;
        assert((v&D3_ACTIVE)&&!waiting);
        if(cmd==D3_CONFIG){epopts[n]=REG(off-8);cfg[n]=REG(off-4);}
        if(cmd==D3_START){
            uintptr_t p=((uintptr_t)REG(off-4)<<32)|REG(off-8);
            unsigned i=d3_slot(n);
            if(n>=2&&d3f.ep[i].type==USB_PIPE_ISO){
                assert(p==(uintptr_t)d3.stream[i].trb);
                assert(!(p&15)&&(d3.stream[i].trb[0].control&1));
                assert((epopts[n]&0x700)==0x700);
                starts[n]++;frames[n]=v>>16;cursor[n]=0;
            }else assert(p==(uintptr_t)d3_trb(n)&&(d3_trb(n)->control&1));
            assert(REG(D3_ENABLE)&(1u<<n));
            v=(v&65535)|((n+1)<<16);
        }
        if(cmd==D3_UPDATE){assert((v>>16)==n+1);updates[n]++;}
        if(cmd==D3_END)assert((v>>16)==n+1&&(v&D3_FORCE));
        if(v&D3_IOC){waiting=off;command=(cmd<<24)|(7<<6)|(n<<1);}
        else v&=~D3_ACTIVE;
    }
    REG(off)=v;
}
static void event(unsigned value){
    assert(route&&REG(D3_COUNT)<D3_RING);
    d3.page->events[producer++%(D3_RING/4)]=value;
    REG(D3_COUNT)+=4;
    if(!(REG(D3_SIZE)>>31))assert(d3_irq(252));
}
static void pump(void){
    for(unsigned i=0;i<64;i++){
        if(waiting){REG(waiting)&=~D3_ACTIVE;waiting=0;event(command);}
        if(!d3_pending())return;
        d3_service();
    }
    assert(0);
}
static void finish(unsigned n,unsigned residue){
    assert(d3.index[n]&&residue<=d3_trb(n)->size);
    d3_trb(n)->control&=~1u;d3_trb(n)->size=residue;
    event((1<<6)|(n<<1));pump();
}
static void setup(unsigned type,unsigned req,unsigned value,unsigned index,unsigned len){
    assert(d3.stage==D3_SETUP&&d3.index[0]);
    UsbSetup s={type,req,value,index,len};
    memcpy(d3.page->control,&s,sizeof s);
    finish(0,0);
}
static void status(unsigned n){
    assert(d3.stage==D3_WAIT);
    event((2<<12)|(3<<6)|(n<<1));pump();
    assert(d3.stage==D3_STATUS2||d3.stage==D3_STATUS3);
    finish(n,0);assert(d3.stage==D3_SETUP);
}
static unsigned callbacks,cancelled,received;
static void done(UsbTransfer *r,enum UsbDeviceEvent result,unsigned bytes){
    assert(!r->queued);
    callbacks++;
    if(result==USB_DEV_CANCELLED)cancelled++;
    else{assert(result==USB_DEV_COMPLETE);received+=bytes;}
}
#include "relay_check.h"
static int control(void *ctx,const UsbSetup *s,uint8_t *p,unsigned cap){
    if(s->request==0x61)return forward_control(s,p,cap);
    if(s->type==0x40&&cap==7)return p[6]==55?0:-1;
    if(s->type==0xc0&&cap>64){memset(p,42,64);return 64;}
    return -1;
}
static void enumerate(UsbDevicePort *port){
    assert(d3.phase==D3_RESETTING&&route&&!port->connected);
    now=d3.due;d3_service();
    assert(port->connected&&REG(D3_CTL)==D3_RUN&&REG(D3_ENABLE)==3);
    assert(REG(D3_SIZE)==1024&&REG(D3_EVENT)==(uint32_t)(uintptr_t)pool);
    event(0x101);pump();event(0x201);pump();
    assert(port->high);
    setup(128,6,256,0,64);
    assert(d3.stage==D3_DATA&&d3_trb(1)->size==18&&d3.page->control[1]==1);
    finish(1,0);status(0);
    setup(0,5,7,0,0);status(1);
    assert(port->address==7&&REG(D3_CFG)==56);
    setup(0,9,1,0,0);status(1);
    assert(port->configured==1&&REG(D3_ENABLE)==15);
}
static void start(UsbDevicePort *port){
    assert(port->connect(port,1));
    enumerate(port);
}
static unsigned plugs,detaches,lost;
static void plug_event(void *ctx,enum UsbDeviceEvent event,unsigned key,unsigned value){
    if(event==USB_DEV_DETACH)detaches++;
    if(event==USB_DEV_CONFIG)plugs++;
    assert(event!=USB_DEV_ERROR);
}
static void lost_done(UsbTransfer *r,enum UsbDeviceEvent event,unsigned bytes){
    assert(!r->queued&&event==USB_DEV_CANCELLED&&!bytes&&!route);
    lost++;
}
static void edge(unsigned bits,int powered){
    cable=powered;phy_status|=bits;
    assert(phy_route&&phy_mask==6&&d3_irq(425)&&d3_pending());
    assert(phy_status==16); // unrelated PHY indication remains untouched
    d3_service();
}
static void check_replug(UsbDevicePort *p,UsbDeviceProfile profile){
    profile.reconnect=1;profile.event=plug_event;
    p->caps.reconnect=0;assert(!p->configure(p,&profile));p->caps.reconnect=1;
    assert(p->configure(p,&profile));
    cable=0;assert(p->connect(p,1)&&!d3.due&&!route);
    assert(p->connect(p,0));
    edge(2,1);assert(!route&&!d3.due);
    assert(p->connect(p,1));
    edge(4,0);assert(d3.phase==D3_RESETTING);
    now=d3.due;d3_service();assert(d3.phase==D3_STOPPING);
    edge(2,1);assert(!route);
    now=d3.due;d3_service();
    enumerate(p);
    UsbPipe old=usb_device_pipe(p,1);
    UsbTransfer chain[19]={0};
    for(unsigned i=0;i<19;i++){
        chain[i]=(UsbTransfer){pool+8192+i*512,512,lost_done};
        assert(p->enqueue(p,1,chain+i));
    }
    pump();
    edge(6,1);
    assert(!route&&d3.phase==D3_STOPPING&&!lost);
    now=d3.due;d3_service();
    assert(!route&&lost==8&&d3_pending());
    d3_service();assert(!route&&lost==16);
    d3_service();assert(route&&lost==19);
    enumerate(p);
    assert(!usb_device_live(&old)&&old.generation!=p->generation);
    uint32_t generation=p->generation;
    event(0x101);pump();assert(p->generation&&p->generation!=generation);
    for(unsigned i=0;i<256;i++){
        edge(4,0);assert(d3.phase==D3_STOPPING);
        now=d3.due;d3_service();
        assert(!d3_pending()&&!d3.due&&!p->connected&&!route&&!p->configured);
        edge(2,1);enumerate(p);
    }
    assert(plugs==258&&detaches==258);
    event(1);edge(4,0);edge(2,1);assert(p->connect(p,0));
    now=d3.due;d3_service();
    assert(d3.phase==D3_IDLE&&!route&&!session.armed&&!REG(D3_COUNT));
    assert(!p->connected&&!d3_pending());
    puts("PASS USB-C 256 reattachments, loss during reset, rapid replug, 19 DMA returns and explicit stop");
}
static unsigned returned,failed,aborted,total;
static void periodic_done(UsbTransfer *r,enum UsbDeviceEvent result,unsigned bytes){
    assert(!r->queued);
    if(result==USB_DEV_ERROR)failed++;
    else if(result==USB_DEV_CANCELLED)aborted++;
    else{assert(result==USB_DEV_COMPLETE);total+=bytes;}
    returned++;
}
static void token(unsigned n,unsigned frame){
    event((frame<<16)|(3<<6)|(n<<1));
}
static void interval(unsigned n,UsbTransfer *r,unsigned residue,int missed){
    assert(d3.index[n]==n+1);
    unsigned i=d3_slot(n);
    volatile D3Trb *t=d3.stream[i].trb+cursor[n];
    if(t->control==0x81){
        assert(((uintptr_t)t->hi<<32|t->lo)==(uintptr_t)d3.stream[i].trb);
        cursor[n]=0;t=d3.stream[i].trb;
    }
    cursor[n]++;
    assert(t->control==(0xc61|(n&1?0:8)));
    unsigned size=d3f.ep[i].size;
    assert((t->size>>24)==(d3f.port.high?(r->bytes>size)+(r->bytes>2*size):0));
    assert((t->size&0xffffff)==r->bytes&&((uintptr_t)t->hi<<32|t->lo)==(uintptr_t)r->data);
    t->control&=~1u;t->size=residue|(missed?1u<<28:0);
    event((missed?8u<<12:0)|(2<<6)|(n<<1));
}
static void check_iso(UsbDevicePort *p,UsbDeviceProfile profile){
    uint8_t fs[]={9,2,55,0,1,1,0,128,0,9,4,0,0,2,255,0,0,0,
                  7,5,1,2,64,0,0,7,5,129,2,64,0,0,
                  9,4,0,1,2,255,0,0,0,7,5,130,1,64,0,3,7,5,2,1,64,0,1};
    uint8_t hs[sizeof fs];memcpy(hs,fs,sizeof fs);
    hs[22]=hs[29]=0;hs[23]=hs[30]=2;
    hs[45]=hs[52]=0;hs[46]=hs[53]=20;hs[47]=1;
    UsbDescriptor low={fs,sizeof fs},high={hs,sizeof hs};
    profile.full=&low;profile.high=&high;profile.bytes=7168;
    hs[47]=15;assert(!p->configure(p,&profile));hs[47]=1;
    deny=1;assert(!p->configure(p,&profile)&&page_count==1);deny=0;
    assert(p->configure(p,&profile)&&page_count==2);
    start(p);setup(1,11,1,0,0);status(1);
    assert(p->endpoint(p,130)->payload==3072&&!p->halt(p,130,1));
    assert(!p->submit(p,2,1024));
    REG(D3_STATUS)=7<<3;
    assert(d3_iso_frame(7,4)==16&&d3_iso_frame(0xc007,14)==0xe000);
    UsbTransfer q[12]={0};
    for(unsigned j=0;j<12;j++)q[j]=(UsbTransfer){pool+12288+j*3072,(j%3+1)*1024,periodic_done};
    UsbTransfer rx={pool+53248,3072,periodic_done};
    UsbTransfer overlap={pool+61440,64,periodic_done};
    assert(!p->enqueue(p,130,&overlap));
    for(unsigned j=0;j<12;j++)assert(p->enqueue(p,130,q+j));
    pump();assert(!waiting&&!d3.index[5]&&!d3_pending());
    REG(D3_STATUS)=1<<3;
    token(5,0xfffe);token(4,0x3fff);pump();
    assert(frames[5]==5&&!d3.index[4]&&starts[5]==1);
    assert(p->enqueue(p,2,&rx));pump();assert(frames[4]==0x4005);
    for(unsigned j=0;j<12;j++){
        interval(5,q+j,0,0);
        if(j==3)interval(4,&rx,48,0);
        pump();
    }
    assert(returned==13&&total==12*2048+3072-48&&!failed&&!aborted);
    assert(!d3.index[5]&&!d3.index[4]&&starts[5]==1&&updates[5]==6);
    puts("PASS DWC3 ISO bidirectional queues, FIFO order, frame rollover, triple transactions and short OUT");
    for(unsigned j=0;j<3;j++)assert(p->enqueue(p,130,q+j));
    token(5,1);pump();
    interval(5,q,0,1);d3_service();
    assert(waiting&&d3.cmd==D3_END&&q[0].queued&&!failed);
    pump();assert(failed==1&&aborted==2&&returned==16);
    assert(p->enqueue(p,130,q));token(5,2);d3_service();
    assert(d3.cmd==D3_START);REG(waiting)|=2<<12;command|=2<<12;
    pump();assert(!d3.index[5]&&failed==2&&returned==17&&p->connected);
    assert(p->enqueue(p,2,&rx));pump();assert(!d3.index[4]);
    assert(p->cancel(p,2));pump();assert(aborted==3&&!rx.queued);
    // Keep a rolling queue in both directions. Advance the producer in
    // bursts of three so a single interrupt covers several completions.
    for(unsigned j=0;j<12;j++){
        if(j>=6)q[j].bytes=3072;
        assert(p->enqueue(p,j<6?130:2,q+j));
    }
    unsigned base=returned,tx=starts[5],out=starts[4];
    token(5,5);token(4,5);pump();
    for(unsigned j=0;j<1024;j++){
        unsigned offset=(j&1)*3;
        for(unsigned k=offset;k<offset+3;k++){
            interval(5,q+k,0,0);interval(4,q+6+k,k,0);
        }
        pump();
        for(unsigned k=offset;k<offset+3;k++){
            assert(!q[k].queued&&!q[6+k].queued);
            assert(p->enqueue(p,130,q+k)&&p->enqueue(p,2,q+6+k));
        }
        pump();
    }
    assert(returned==base+6144&&starts[5]==tx+1&&starts[4]==out+1&&failed==2);
    assert(p->cancel(p,2));pump();
    assert(aborted==9&&d3.index[5]&&!d3.index[4]);
    for(unsigned j=0;j<6;j++)interval(5,q+j,0,0);
    pump();assert(returned==base+6156&&!d3.index[5]);
    puts("PASS DWC3 6144 duplex intervals, batched IRQs, continuous refill and independent stop");
    route_begin_kind(p,0,USB_PIPE_ISO,NULL);token(4,5);pump();
    interval(4,&path.relay.packet,3072-9,0);pump();route_host_return();
    assert(usb_routes_idle(&routes)&&routes.result==USB_DEV_COMPLETE);
    route_begin_kind(p,1,USB_PIPE_ISO,pool+16384);route_pair_ready();token(5,5);pump();
    interval(5,&lanes[0].relay.packet,0,0);interval(5,&lanes[1].relay.packet,0,0);pump();
    route_pair_finished();
    puts("PASS DWC3 ISO two in-flight IN buffers, short OUT and incompatible intervals");
    assert(p->enqueue(p,130,q));token(5,5);pump();
    setup(1,11,0,0,0);status(1);
    assert(aborted==10&&!q->queued&&!p->endpoint(p,130)&&p->endpoint(p,129));
    puts("PASS DWC3 ISO missed interval, bus expiry, pre-token cancel and active alternate switch");
    event(0x101);pump();REG(D3_STATUS)=1;event(0x201);pump();
    setup(0,5,7,0,0);status(1);setup(0,9,1,0,0);status(1);
    setup(1,11,1,0,0);status(1);
    q->bytes=64;assert(p->enqueue(p,130,q));token(5,9);pump();
    assert(frames[5]==12);
    interval(5,q,0,0);d3_service();
    assert(d3.cmd==D3_END&&!q->queued&&p->enqueue(p,130,q));
    pump();assert(q->queued&&!d3.index[5]);
    token(5,14);pump();assert(frames[5]==16);
    interval(5,q,0,0);pump();assert(!q->queued&&aborted==10);
    assert(p->connect(p,0));now=d3.due;d3_service();
    puts("PASS DWC3 ISO full-speed interval alignment, reuse during END and deferred DMA page release");
}
static void super_test(UsbDevicePort *p,UsbDeviceProfile profile){
    uint8_t ss[]={
        9,2,101,0,1,1,0,128,0,
        9,4,0,0,2,255,0,0,0,
        7,5,129,2,0,4,0,6,48,7,0,0,0,
        7,5,1,2,0,4,0,6,48,3,0,0,0,
        9,4,0,1,2,255,0,0,0,
        7,5,130,1,0,4,1,6,48,3,2,0,48,
        7,5,2,1,0,4,1,6,48,1,0,1,4,
        9,4,0,2,1,255,0,0,0,
        7,5,131,3,0,4,2,6,48,1,0,20,5};
    UsbDescriptor super={ss,sizeof ss};
    profile.super=&super;profile.bytes=18432;
    assert(p->caps.super_speed);
    // Reject broken companions before the driver claims DMA or changes roles.
    unsigned bad[][2]={{2,100},{5,2},{25,7},{26,49},{27,16},{28,1},{29,1},
                       {60,0},{63,3},{65,49},{78,9},{98,1},{100,9}};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        unsigned off=bad[i][0],v=ss[off];
        ss[off]=bad[i][1];assert(!p->configure(p,&profile));ss[off]=v;
    }
    profile.bytes=17727;assert(!p->configure(p,&profile));profile.bytes++;
    assert(p->configure(p,&profile)&&p->connect(p,1));
    now=d3.due;d3_service();
    assert((REG(D3_CFG)&7)==4&&p->connected&&((cfg[0]>>3)&2047)==512);
    // Host request is already in the ring before software sees ConnectDone.
    REG(D3_STATUS)=4;event(0x101);event(0x201);
    UsbSetup first={128,6,256,0,18};
    memcpy(d3.page->control,&first,sizeof first);finish(0,0);
    uint8_t *data=d3.page->control;
    assert(p->super&&!p->high&&d3_trb(1)->size==18&&data[7]==9&&usb_word(data+2)==0x300);
    assert((cfg[0]>>31)&&(cfg[1]>>31)&&((cfg[1]>>3)&2047)==512);
    finish(1,0);status(0);
    setup(128,6,0xf00,0,5);assert(d3_trb(1)->size==5&&data[4]==2);finish(1,0);status(0);
    setup(128,6,0xf00,0,64);
    assert(d3_trb(1)->size==22&&usb_word(data+2)==22&&usb_word(data+16)==14);
    finish(1,0);status(0);
    setup(128,6,512,0,512);
    assert(d3_trb(1)->size==sizeof ss&&!memcmp(data,ss,sizeof ss));finish(1,0);status(0);
    setup(128,6,0x600,0,10);assert(d3.stage==D3_SETUP);
    setup(128,6,0x700,0,10);assert(d3.stage==D3_SETUP);
    setup(0,5,9,0,0);status(1);
    setup(0,0x30,0,0,6);assert(d3_trb(0)->size==512);
    memset(data,21,6);finish(0,506);status(1);assert(p->sel[5]==21);
    setup(0,0x31,510,0,0);status(1);assert(p->isoch_delay==510);
    setup(0,9,1,0,0);status(1);
    assert(p->configured==1&&((cfg[3]>>22)&15)==7&&((cfg[2]>>22)&15)==3);
    assert(p->endpoint(p,129)->size==1024);
    setup(0,1,48,0,0);status(1);
    setup(0,3,48,0,0);assert(d3.stage==D3_SETUP);
    setup(0,1,49,0,0);status(1);
    assert(p->submit(p,129,1024));pump();finish(3,0);
    puts("PASS SuperSpeed descriptor pairs, BOS, 512-byte EP0, early setup, SET_SEL and bulk bursts");
    setup(1,11,1,0,0);status(1);
    UsbPipe in=usb_device_pipe(p,130),out=usb_device_pipe(p,2);
    assert(in.payload==12288&&out.payload==1025&&out.capacity==2048);
    UsbTransfer tx={in.data,in.payload,periodic_done},rx={out.data,out.capacity,periodic_done};
    unsigned before=total;
    assert(usb_pipe_submit(&in,&tx)&&usb_pipe_submit(&out,&rx));
    REG(D3_STATUS)=4|(209u<<3);assert(p->frame(p)==26);
    token(5,209);token(4,209);pump();assert(frames[5]==213&&frames[4]==213);
    interval(5,&tx,0,0);interval(4,&rx,1023,0);pump();
    assert(total-before==12288+1025);
    unsigned errors=failed;
    assert(usb_pipe_submit(&out,&rx));token(4,212);pump();
    interval(4,&rx,1022,0);pump(); // 1,026 wire bytes exceed the declared interval
    assert(failed==errors+1&&total-before==12288+1025&&!rx.queued&&p->connected);
    setup(1,11,2,0,0);status(1);
    assert(!p->endpoint(p,130)&&p->endpoint(p,131)->payload==1300);
    assert(!p->submit(p,131,1301)&&p->submit(p,131,1300));pump();finish(7,0);
    puts("PASS SuperSpeed periodic IN/OUT, rounded DMA, interval payload, interrupt and ISO alternate");
    // Keep the profile connected while the cable negotiates a different speed.
    for(unsigned speed=0;speed<2;speed++){
        event(0x101);REG(D3_STATUS)=speed;event(0x201);pump();
        assert(!p->super&&p->high==!speed&&!p->isoch_delay&&!p->sel[5]);
        assert(((cfg[0]>>3)&2047)==64&&((cfg[1]>>3)&2047)==64);
        setup(128,6,256,0,64);assert(data[7]==64&&usb_word(data+2)==0x210);
        finish(1,0);status(0);
        setup(128,6,0x700,0,9);assert(data[1]==7);finish(1,0);status(0);
        setup(0,5,1,0,0);status(1);setup(0,9,1,0,0);status(1);
        assert(p->endpoint(p,1)->size==(speed?64:512)&&!p->endpoint(p,1)->burst);
    }
    // A status token can follow SET_ADDRESS in the very same batch.
    event(0x101);REG(D3_STATUS)=4;event(0x201);
    UsbSetup address={0,5,12,0,0};
    memcpy(data,&address,sizeof address);
    d3_trb(0)->control&=~1u;d3_trb(0)->size=0;
    event(1<<6);event((2<<12)|(3<<6)|2);pump();
    assert(p->super&&p->address==12&&d3.stage==D3_STATUS2&&d3.index[1]);
    finish(1,0);
    assert(p->connect(p,0));now=d3.due;d3_service();
    puts("PASS SuperSpeed to high/full reconnect, qualifier policy and endpoint resizing");
}
int main(void){
    uint8_t id[]={18,1,0,2,0,0,0,64,1,0,1,0,0,1,0,0,0,1};
    uint8_t fs[]={9,2,48,0,1,1,0,160,0,9,4,0,0,2,255,0,0,0,
                  7,5,1,2,64,0,0,7,5,129,2,64,0,0,
                  9,4,0,1,1,255,0,0,0,7,5,130,3,16,0,4};
    uint8_t hs[sizeof fs];memcpy(hs,fs,sizeof fs);
    hs[22]=hs[29]=0;hs[23]=hs[30]=2;
    UsbDescriptor low={fs,sizeof fs},high={hs,sizeof hs};
    UsbDeviceProfile profile={id,&low,&high,1,pool+4096,1088,NULL,control,NULL};
    deny=1;d3_attach();assert(!usb_device_port());deny=0;
    REG(D3_STATUS)=D3_HALTED;REG(0xc110)=0x2000;
    d3_port.vid=0x1234;d3_port.pid=0x5678;
    vbus.grf=PHY_BASE;vbus.available=1;cable=0;
    phy_mask=8;d3_attach();
    assert(!phy_route&&phy_mask==8&&!usb_device_port()&&!page_count);
    phy_mask=0;drop_mask=1;d3_attach();drop_mask=0;
    assert(!phy_route&&!usb_device_port()&&!page_count);
    d3_attach();
    UsbDevicePort *p=usb_device_port();assert(p&&p->caps.in==14&&p->caps.out==14);
    assert(phy_route&&phy_mask==6&&p->caps.reconnect&&!route&&!d3.due&&!p->connected);
    unsigned reads=phy_reads;
    for(unsigned i=0;i<10000;i++)assert(!d3_pending());
    assert(reads==phy_reads&&!d3_irq(426)&&!p->configure(p,&profile));
    cable=1;phy_status=18;
    assert(d3_irq(425)&&phy_status==16&&d3_pending()&&!route);
    d3_service();
    assert(route&&d3.due&&!p->connected);
    now=d3.due;d3_service();assert(p->connected);
    event(0x101);pump();event(0x201);pump();
    setup(128,6,256,0,64);
    assert(usb_word(d3.page->control+8)==0x1234&&usb_word(d3.page->control+10)==0x5678);
    finish(1,0);status(0);
    setup(128,6,512,0,64);
    assert(d3_trb(1)->size==18&&!d3.page->control[13]);
    finish(1,0);status(0);
    setup(0,5,7,0,0);status(1);setup(0,9,1,0,0);status(1);
    assert(p->configured==1&&REG(D3_ENABLE)==3&&!p->endpoint(p,129)&&page_count==1);
    assert(p->connect(p,0));now=d3.due;d3_service();assert(!route);
    puts("PASS shared control-only profile, identity descriptors and no data endpoints");
    check_replug(p,profile);
    profile.arena=pool;assert(!p->configure(p,&profile));profile.arena=pool+4096;
    profile.bytes--;assert(!p->configure(p,&profile));profile.bytes++;
    hs[44]=0;assert(!p->configure(p,&profile));hs[44]=3;
    assert(p->configure(p,&profile));
    REG(D3_STATUS)=D3_HALTED;REG(0xc110)=0x1000;
    assert(!p->connect(p,1));REG(0xc110)=0x2000;
    cable=0;assert(!p->connect(p,1));cable=1;
    deny=1;assert(!p->connect(p,1)&&!route);deny=0;
    start(p);
    setup(0x40,10,0,0,7);assert(d3_trb(0)->size==64);
    d3.page->control[6]=55;finish(0,57);status(1);
    setup(0xc0,10,0,0,100);
    assert(d3_trb(1)->size==64&&d3_trb(1)[1].size==0&&(d3_trb(1)->control&4));
    d3_trb(1)[1].control&=~1u;finish(1,0);status(0);
    setup(0,5,250,0,0);assert(d3.stage==D3_SETUP);
    puts("PASS DWC3 registry, role, arena, high-speed EP0, class OUT, chained IN and stall");
    test_ep0_open();
    setup(0xc0,0x61,0,0,12);assert(d3.stage==D3_DEFER);test_ep0_return();pump();
    assert(d3_trb(1)->size==5&&!memcmp(d3.page->control,"reply",5));
    finish(1,0);status(0);
    setup(0x40,0x61,0,0,12);memcpy(d3.page->control,"source write",12);finish(0,52);
    assert(d3.stage==D3_DEFER);
    event((2<<12)|(3<<6)|2);pump();test_ep0_return();pump();
    assert(d3.stage==D3_STATUS3);finish(1,0);
    usb_class_unregister(&relay_source);
    puts("PASS DWC3 deferred EP0 IN/OUT and early status token");
    UsbPipe out=usb_device_pipe(p,1),in=usb_device_pipe(p,129);
    assert(out.payload==512&&in.payload==512);
    test_relay_begin(p);pump();
    finish(2,503);test_relay_forwarded();
    finish(3,0);assert(test_returns==1);
    puts("PASS DWC3 shared OUT to IN relay");
    route_begin(p,0);pump();finish(2,503);route_host_return();
    assert(usb_routes_idle(&routes)&&routes.result==USB_DEV_COMPLETE);
    route_begin(p,1);route_host_return();pump();
    assert(p->endpoint(p,129)->data[8]==9);
    finish(3,0);
    assert(usb_routes_idle(&routes)&&routes.result==USB_DEV_COMPLETE);
    puts("PASS DWC3 mapped host class transfers in both directions");
    UsbTransfer a={out.data,512,done},b={in.data,64,done};
    assert(usb_pipe_submit(&out,&a)&&usb_pipe_submit(&in,&b));
    pump();finish(2,400);finish(3,0);
    assert(callbacks==2&&received==176);
    assert(usb_pipe_submit(&out,&a));pump();
    assert(usb_pipe_cancel(&out));d3_service();
    assert(waiting&&d3.cmd==D3_END&&a.queued&&callbacks==2);
    pump();assert(cancelled==1&&!a.queued);
    setup(2,3,0,129,0);status(1);assert(!usb_pipe_submit(&in,&b));
    setup(2,1,0,129,0);status(1);
    assert(usb_pipe_submit(&in,&b));pump();
    setup(1,11,1,0,0);status(1);
    assert(cancelled==2&&!p->endpoint(p,129)&&!usb_pipe_submit(&in,&b));
    assert(p->endpoint(p,130)->type==USB_PIPE_INTERRUPT&&REG(D3_ENABLE)==35);
    assert(p->submit(p,130,12));pump();finish(5,0);
    for(unsigned j=0;j<30;j++){
        for(unsigned i=0;i<20;i++)event(i&1?0x401:0x30601);
        d3_service();assert(REG(D3_COUNT)==16&&d3.irq);pump();
    }
    assert(!p->suspended&&producer>512);
    event(0x30601);pump();now+=5000;
    assert(p->suspended&&!p->wake(p));
    event(0x401);pump();setup(0,3,1,0,0);status(1);
    assert(p->wakeup&&!p->wake(p));
    event(0x20601);pump();assert(!p->suspended);
    REG(D3_STATUS)=3u<<18;
    event(0x30601);pump();now+=4999;
    assert(!p->wake(p)&&!p->submit(p,130,8));
    event(0x30601);pump();now++;
    REG(D3_STATUS)|=1u<<29;assert(!p->wake(p));REG(D3_STATUS)&=~(1u<<29);
    cable=0;assert(!p->wake(p));cable=1;
    assert(p->wake(p)&&REG(D3_CTL)==(D3_RUN|256)&&(REG(D3_EVENTS)&8));
    REG(D3_CTL)=D3_RUN;
    assert(!p->wake(p));
    event(0x80301);pump();assert(p->suspended);
    REG(D3_STATUS)=0;event(0x301);pump();assert(!p->suspended&&!(REG(D3_EVENTS)&8));
    setup(0,1,1,0,0);status(1);assert(!p->wakeup);
    puts("PASS DWC3 remote wake, permission, link state, 5 ms threshold and duplicate events");
    puts("PASS DWC3 short bulk, END retirement, halt, interrupt alternate, stale pipe and ring wrap");
    assert(p->submit(p,130,16));pump();event(0x101);pump();
    assert(!p->configured&&!p->endpoint(p,130)&&!p->address&&REG(D3_ENABLE)==3);
    REG(D3_STATUS)=1;event(0x201);pump();assert(!p->high);
    setup(0,5,4,0,0);status(1);setup(0,9,1,0,0);status(1);
    assert(p->endpoint(p,129)->size==64);
    event(1);d3_service();assert(!d3_pending());now=d3.due;d3_service();
    assert(!route&&!p->connected&&usb_device_port()==p);
    check_iso(p,profile);
    assert(p->configure(p,&profile)&&page_count==1);
    start(p);
    out=usb_device_pipe(p,1);
    assert(usb_pipe_submit(&out,&a));d3_service();
    assert(waiting);now=d3.due;d3_service();
    assert(a.queued&&d3.phase==D3_STOPPING);
    now=d3.due;d3_service();
    assert(!a.queued&&cancelled==3&&!usb_device_port()&&!route&&!phy_route&&!phy_mask);
    puts("PASS DWC3 active reset, full speed, disconnect, reconnect and command timeout");
    // A failed stop cannot return caller buffers. Recreate a fresh controller.
    d3=(struct D3Controller){0};d3f=(UsbFunction){0};waiting=0;
    d3_port.vid=d3_port.pid=0;
    page_count=0;d3_port.super=1;
    d3_attach();p=usb_device_port();assert(p&&!route&&!d3.due&&!p->connect(p,1));
    super_test(p,profile);
    assert(p->configure(p,&profile)&&page_count==1);
    start(p);assert(p->enqueue(p,1,&a));pump();
    REG(D3_COUNT)=D3_RING+4;assert(d3_irq(252));d3_service();
    REG(D3_STATUS)=0;now=d3.due;d3_service();
    assert(d3.phase==D3_FAULT&&a.queued&&!route&&!usb_device_port());
    puts("PASS DWC3 invalid event count and withheld DMA on missing halt");
    return 0;
}
