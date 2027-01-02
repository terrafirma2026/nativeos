// DWC2 register harness for both roles. QEMU's raspi4b only models the host.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include "arm_fixture.h"
#include "drivers/usb/device/dwc2_bus.h"
static struct {unsigned usb_irq,usb_vid,usb_pid,usb,gic,cpu,peripheral;} hw={
    .usb_irq=105,.usb=0x1000,.gic=1,.cpu=1,.peripheral=1};
static struct {const char *driver;} arm_device[1];
unsigned dwc2_controller;
static unsigned arm_count=1,irqs,keycode;
static void arm_keys(const uint8_t *p){keycode=p[2];}
static void arm_pointer(int x,int y,int b,int w){(void)x;(void)y;(void)b;(void)w;}
static void arm_hid_changed(void){}
static uint8_t arena[65536] __attribute__((aligned(64)));
static uint64_t clock_us,hz=1000000;
static uint64_t arm_ticks(void){return clock_us;}
static int dwc_dma_range(uint8_t *p,unsigned n){return !n||((uintptr_t)p-(uintptr_t)arena<=sizeof arena&&n<=sizeof arena-(p-arena));}
static uint32_t regs[0xd00/4];
static unsigned status_reads;
static uint32_t read32(unsigned addr){
    unsigned off=addr-hw.usb;
    if(off==0x14)status_reads++;
    return regs[off/4];
}
static void write32(unsigned addr,uint32_t v){
    unsigned off=addr-hw.usb;
    if(off==4||off==0x14||off==0x508||(off>=0x900&&(off&31)==8))regs[off/4]&=~v;
    else regs[off/4]=v;
}
static int deny_irq;
static int gic_route(unsigned n,int on){
    assert(n==105&&on);
    if(deny_irq)return 0;
    irqs++;return 1;
}
static void arm_log(const char *s){(void)s;}
static uint32_t dwc_dma(uint8_t *,unsigned,int);
static void dwc_dma_complete(uint8_t *,unsigned);
#include "drivers/usb/device/dwc2.h"
static unsigned rx_prepare,rx_complete;
static uint32_t dwc_dma(uint8_t *p,unsigned n,int receive){
    if(hw.peripheral&&(p==packet||p==packet+64))assert(receive==(p==packet));
    if(p!=packet&&p!=packet+64){
        assert(p>=arena&&p+n<=arena+sizeof arena&&!((uintptr_t)p&63));
        if(receive)rx_prepare=n;
        return 0xc0020000u+(unsigned)(p-arena);
    }
    assert(n<=64);
    return 0xc0010000u+(unsigned)(p-packet);
}
static void dwc_dma_complete(uint8_t *p,unsigned n){
    assert(p==packet||(p>=arena&&p+n<=arena+sizeof arena));
    if(p!=packet)rx_complete=n;
}
static void irq(unsigned status){
    unsigned before=status_reads;
    regs[DWC_STATUS/4]=status;
    if(status){usb_irq();assert(usb.event&&!usb_read(DWC_MASK));}
    unsigned event=usb.event;usb.event=0;
    dwc_device_step(event);
    assert(status_reads==before+!!status); // timer-only turns leave interrupt status alone
    usb_dispatch(&udc.returns);
    regs[DWC_STATUS/4]=0;
}
static void complete(unsigned i,unsigned flags,unsigned left){
    unsigned reg=dwc_reg(i);
    regs[DWC_DAINT/4]=1u<<i;
    regs[(reg+8)/4]=flags;
    regs[(reg+16)/4]=left;
    if(flags&3)regs[reg/4]&=~DWC_RUN;
    irq(i<16?DWC_IN_IRQ:DWC_OUT_IRQ);
    regs[DWC_DAINT/4]=0;
}
static void setup(unsigned op,unsigned value,unsigned index,unsigned length){
    uint8_t s[]={op,op>>8,value,value>>8,index,index>>8,length,length>>8};
    memcpy(packet,s,8);complete(16,9,0);
}
static void request(unsigned op,unsigned value,unsigned length,int size){
    setup(op,value,0,length);
    if(size<0)assert(usb_read(DWC_IN)&DWC_STALL);
    else{
        assert(!(usb_read(DWC_IN)&DWC_STALL));
        assert(usb_read(DWC_IN+0x10)==((1u<<19)|(unsigned)size));
        assert(usb_read(DWC_IN+0x14)==0xc0010040);
    }
    assert(usb_read(DWC_MASK)==DWC_EVENTS);
}
static void start(void){
    usb_start();
    assert(!usb_device_port()&&usb.phase==DWC_ROLE&&usb.due);
    regs[DWC_RST/4]=1u<<31;
    dwc_device_step(0);
    assert(!usb_device_port()&&usb.phase==DWC_RESET&&usb.due);
    regs[DWC_RST/4]=1u<<31;
    dwc_device_step(0);
    assert(usb.phase==DWC_READY&&!usb.due&&arm_device[0].driver);
    assert(usb_device_port()==&udc.port&&!usb_device_next(&udc.port));
}
static void composite(void);
static void boot_input(void);
int main(void){
    regs[0x40/4]=0x4f540000;
    regs[0x48/4]=0x15; // host-only
    dwc_device_start();assert(usb.phase==OFF);
    regs[0x48/4]=0x50;
    dwc_device_start();dwc_device_step(0);
    assert(!usb_device_port()&&!usb.due&&!irqs&&!arm_device[0].driver);
    start();
    assert(!irqs&&(usb_read(DWC_CTL)&DWC_DISCONNECT));
    hw.usb_vid=0x1234;hw.usb_pid=0x5678;
    start();
    assert(irqs==1&&!(usb_read(DWC_CTL)&DWC_DISCONNECT));
    request(0x680,0x100,8,8);
    assert(packet[64]==18&&packet[71]==64);
    request(0x900,1,0,-1);
    request(0x500,128,0,-1);
    request(0x500,5,0,0);assert((usb_read(DWC_CFG)>>4&127)==5);
    request(0x680,0x100,255,18);
    assert(usb_word(packet+72)==hw.usb_vid&&usb_word(packet+74)==hw.usb_pid);
    request(0x680,0x200,9,9);
    request(0x680,0x200,255,18);
    assert(usb_word(packet+66)==18&&packet[73]==9&&packet[78]==0xff);
    request(0x680,0x600,10,10);
    request(0x680,0x700,255,18);
    request(0x900,1,0,0);
    request(0x880,0,1,1);assert(packet[64]==1);
    request(0x500,1,0,-1);
    request(0xa81,0,1,1);
    request(0xb01,0,0,0);
    request(0x80,0,2,2);
    request(0x900,0,0,0);
    request(0x900,1,0,0);
    irq(DWC_BUS_RESET|DWC_OUT_IRQ);
    assert(!udc.port.configured&&!udc.port.address&&!(usb_read(DWC_CFG)&(127u<<4)));
    composite();
    puts("PASS DWC2 device role, timeout, idle disconnect, EP0 enumeration, stalls and bus reset");
    boot_input();
    return 0;
}

static void host_channel(unsigned flags,unsigned left){
    regs[DWC_STATUS/4]=1|(1u<<25);
    regs[0x508/4]=flags;regs[0x510/4]=left;
    usb_irq();assert(usb_pending()&&usb.event==flags&&!usb_read(0x508));
    usb.event=0;dwc_host_step(flags);
}
static void host_deadline(unsigned phase){
    assert(usb.phase==phase&&usb.due>clock_us);
    clock_us=usb.due;dwc_host_step(0);
}
static void host_control(unsigned phase,const uint8_t *data,unsigned n){
    assert(usb.phase==phase&&!usb.stage&&usb_word(packet+6)==n);
    host_channel(3,0); // SETUP completed
    while(n){
        unsigned bytes=n<usb.packet?n:usb.packet;
        assert(usb.stage==1&&(usb_read(0x510)&0x7ffff)==usb.packet);
        memcpy(packet,data,bytes);data+=bytes;n-=bytes;
        host_channel(3,usb.packet-bytes);
    }
    assert(usb.stage==2&&!(usb_read(0x510)&0x7ffff));
    host_channel(3,0);
}
static void boot_input(void){
    static const uint8_t id[]={18,1,0,2,0,0,0,8,0x34,0x12,0x78,0x56,0,1,0,0,0,1};
    static const uint8_t cfg[]={9,2,25,0,1,1,0,128,10,9,4,0,0,1,3,1,1,0,7,5,129,3,8,0,1};
    hw.peripheral=0;regs[DWC_STATUS/4]=1;usb_start();
    assert(!usb_device_port());
    regs[0x440/4]=3;regs[DWC_STATUS/4]=1|(1u<<24);
    usb_irq();assert(usb.event==1u<<31);usb.event=0;dwc_host_step(1u<<31);
    host_channel(2,0); // stale halt cannot shorten debounce
    host_deadline(DEBOUNCE);host_deadline(RESET);
    regs[0x440/4]=5|(1u<<17);host_deadline(RECOVER);
    host_control(FIRST,id,8);host_control(ADDRESS,0,0);host_deadline(ADDRESSED);
    host_control(DEVICE,id,sizeof id);host_control(CONFIG,cfg,9);host_control(SIZE,cfg,sizeof cfg);
    host_control(SET_CONFIG,0,0);host_control(PROTOCOL,0,0);
    assert(dwc2_hid.vendor==0x1234&&dwc2_hid.product==0x5678&&dwc2_hid.role==1);
    host_deadline(READY);host_channel(18,0);assert(usb.due==clock_us+dwc2_hid.interval);
    host_deadline(READY);packet[2]=4;host_channel(3,0);assert(keycode==4);
    puts("PASS DWC2 boot keyboard debounce, multi-packet control, interrupt NAK and input");
}

static unsigned events[USB_DEV_DETACH+1],key,value,writes;
static void event(void *ctx,enum UsbDeviceEvent e,unsigned k,unsigned v){
    assert(ctx==arena);
    events[e]++;key=k;value=v;
}
#include "relay_check.h"
static int control(void *ctx,const UsbSetup *r,uint8_t *data,unsigned cap){
    assert(ctx==arena);
    if(r->request==0x61)return forward_control(r,data,cap);
    if(r->type==130&&r->request==12&&cap==2){
        data[0]=0x34;data[1]=2;return 2;
    }
    if(!r->type&&r->request==7&&cap==4&&r->value==0x301){
        assert(data[0]==4&&data[1]==3&&data[2]==65&&!data[3]);
        writes++;return 0;
    }
    if(r->type==0xc0&&r->request==1&&cap>=128){
        for(unsigned i=0;i<128;i++)data[i]=i;
        return 128;
    }
    if(r->type==0x40&&r->request==2&&cap==65){
        assert(data[0]==42&&data[63]==42&&data[64]==43);
        writes++;return 0;
    }
    return -1;
}
static void interrupted_control(void){
    // A delayed completion after reset cannot finish the old OUT request.
    setup(0x240,0,0,65);memset(packet,42,64);complete(16,1,0);
    irq(DWC_BUS_RESET);packet[0]=43;complete(16,1,63);
    assert(!writes&&!dwc.rx);
    irq(DWC_ENUM);
    // A failed IN stage discards its remaining bytes and terminating ZLP.
    request(0x1c0,0,200,64);complete(0,4,0);complete(0,1,0);
    assert((usb_read(DWC_IN)&DWC_STALL)&&!dwc.tx&&!dwc.zlp);
}
static void concurrent_stops(UsbDevicePort *d){
    // A replacement SETUP abandons the change but the old DMA still retires.
    assert(d->submit(d,129,8));setup(0x900,7,0,0);assert(dwc.pending);
    request(0x880,0,1,1);assert(packet[64]==1&&!dwc.pending);
    complete(1,64,0);complete(1,2,0);
    regs[DWC_RST/4]=0;clock_us=usb.due;irq(0);
    assert(d->configured==1&&!d->endpoint(d,129)->busy);
    unsigned before=events[USB_DEV_CANCELLED];
    assert(d->submit(d,129,8)&&d->submit(d,131,8)&&d->submit(d,1,512)&&d->submit(d,3,16));
    setup(0x900,7,0,0);
    assert(dwc.pending&&d->configured==1&&(usb_read(DWC_MASK)&DWC_NAK));
    irq(DWC_NAK);complete(17,2,0);
    assert((usb_read(DWC_CTL)&(1u<<9))&&!d->submit(d,1,512));
    complete(19,2,0);assert(!(usb_read(DWC_CTL)&(1u<<9)));
    // Finish FIFO 3 before FIFO 1 even when the lower bit arrives mid-flush.
    complete(3,64,0);complete(3,2,0);
    complete(1,64,0);complete(1,2,0);
    assert(usb_read(DWC_RST)==(32|(3<<6))&&dwc.pending);
    regs[DWC_RST/4]=0;clock_us=usb.due;irq(0);
    assert(usb_read(DWC_RST)==(32|(1<<6))&&dwc.pending&&d->configured==1);
    regs[DWC_RST/4]=0;clock_us=usb.due;irq(0);
    assert(!usb.due&&!dwc.pending&&events[USB_DEV_CANCELLED]==before+4);
    assert(d->configured==7&&!d->endpoint(d,1)&&!d->wakeup&&usb_read(DWC_ENABLE)==DWC_EP0);
    puts("PASS interrupted EP0, superseded configuration, shared OUT NAK and serialized IN flushes");
}
static unsigned completed,cancelled,actual,failures;
static void done(UsbDeviceTransfer *r,enum UsbDeviceEvent e,unsigned n){
    assert(!r->queued&&!r->next);
    if(e==USB_DEV_ERROR){assert(!n);failures++;return;}
    if(e==USB_DEV_CANCELLED){assert(!n);cancelled++;return;}
    assert(e==USB_DEV_COMPLETE);completed++;actual=n;
}
static unsigned returned;
static void ordered(UsbDeviceTransfer *r,enum UsbDeviceEvent e,unsigned n){
    assert(!r->queued&&!r->next&&e==USB_DEV_CANCELLED&&!n);
    assert(r->data==arena+16384+64*returned);
    returned++;
}
static void queued_bulk(UsbDevicePort *d){
    test_relay_begin(d);
    complete(17,1,503);test_relay_forwarded();
    complete(1,1,0);assert(test_returns==1);
    puts("PASS DWC2 shared OUT to IN relay");
    route_begin(d,0);complete(17,1,503);route_host_return();
    assert(usb_routes_idle(&routes)&&routes.result==USB_DEV_COMPLETE);
    route_begin(d,1);route_host_return();
    assert(d->endpoint(d,129)->data[8]==9);
    complete(1,1,0);
    assert(usb_routes_idle(&routes)&&routes.result==USB_DEV_COMPLETE);
    puts("PASS DWC2 mapped host class transfers in both directions");
    UsbDeviceTransfer a={.data=arena+8192,.bytes=4096,.done=done};
    UsbDeviceTransfer b={.data=arena+12288,.bytes=600,.done=done};
    UsbDeviceTransfer c={.data=arena+16384,.bytes=0,.done=done};
    assert(!d->enqueue(d,1,&b)&&!d->enqueue(d,1,&c));
    b.data++;assert(!d->enqueue(d,129,&b));b.data--;
    rx_prepare=rx_complete=0;
    UsbPipe pipe=usb_device_pipe(d,129);
    assert(pipe.address==129&&pipe.kind==USB_PIPE_BULK&&!usb_pipe_submit(&pipe,&a));
    pipe=usb_pipe_region(pipe,a.data,4096);
    assert(!usb_pipe_submit(&pipe,&b));
    assert(usb_pipe_submit(&pipe,&a)&&!usb_pipe_submit(&pipe,&a)&&!d->enqueue(d,1,&a));
    assert(d->enqueue(d,129,&b)&&d->enqueue(d,129,&c)&&!d->submit(d,129,0));
    unsigned reg=dwc_reg(1);
    assert(usb_read(reg+16)==((8u<<19)|4096)&&usb_read(reg+20)==0xc0022000);
    complete(1,1,0);assert(completed==1&&actual==4096&&!a.queued&&b.queued);
    assert(usb_read(reg+16)==((2u<<19)|600)&&usb_read(reg+20)==0xc0023000);
    complete(1,1,0);assert(actual==600&&usb_read(reg+16)==1u<<19);
    complete(1,1,0);assert(completed==3&&!actual&&!d->endpoint(d,129)->busy);
    assert(!rx_prepare&&!rx_complete);
    assert(d->enqueue(d,1,&a)&&rx_prepare==4096&&!rx_complete);
    complete(17,1,3040);assert(actual==1056&&rx_complete==actual);
    b.bytes=1024;
    pipe=usb_device_pipe(d,1);
    assert(d->enqueue(d,1,&a)&&d->enqueue(d,1,&b)&&usb_pipe_cancel(&pipe));
    assert(!d->enqueue(d,1,&b));irq(DWC_NAK);complete(17,2,0);
    assert(cancelled==2&&!a.queued&&!b.queued&&!d->endpoint(d,1)->busy);
    // Cross the former limit and an 8-bit counter boundary. No payload pool is reserved.
    enum { COUNT=513 };
    UsbDeviceTransfer list[COUNT]={0};
    for(unsigned k=0;k<COUNT;k++){
        list[k].data=arena+16384+k*64;list[k].bytes=1;list[k].done=ordered;
        assert(d->enqueue(d,129,&list[k]));
    }
    irq(DWC_BUS_RESET|DWC_IN_IRQ);
    assert(returned==USB_CALLBACK_BUDGET&&!d->configured&&!d->connect(d,0));
    assert(list[returned].queued&&udc.returns.first->first==&list[returned]);
    complete(1,1,0);assert(completed==4);
    irq(DWC_ENUM);request(0x500,5,0,0);request(0x900,1,0,0);
    // The same endpoint preserves order across reset. Another endpoint
    // gets its callback on this turn even with hundreds of old requests.
    assert(d->enqueue(d,1,&a));complete(17,1,0);
    assert(!a.queued&&actual==4096&&returned<COUNT);
    assert(!d->enqueue(d,129,&list[COUNT-1])&&d->enqueue(d,129,&b));
    complete(1,1,0);assert(b.queued&&!d->endpoint(d,129)->busy);
    assert(d->enqueue(d,1,&a));irq(DWC_BUS_RESET);
    assert(returned<COUNT&&!a.queued&&cancelled==3&&!d->connect(d,0));
    for(unsigned turns=0;udc.returns.first;turns++){
        assert(turns<COUNT);
        unsigned before=returned;
        usb_dispatch(&udc.returns);
        assert(returned-before<=USB_CALLBACK_BUDGET);
    }
    assert(returned==COUNT&&!udc.returns.last&&completed==6&&actual==1024&&cancelled==3);
    unsigned generation=d->generation;
    assert(!a.queued&&!b.queued&&d->connect(d,0));
    assert(d->generation&&d->generation!=generation&&d->generation!=pipe.generation);
    deny_irq=1;
    assert(!d->connect(d,1)&&!udc.port.connected&&(usb_read(DWC_CTL)&DWC_DISCONNECT));
    deny_irq=0;
    assert(d->connect(d,1));
    irq(DWC_ENUM);request(0x500,5,0,0);request(0x900,1,0,0);
    assert(d->enqueue(d,1,&a)&&d->enqueue(d,1,&b));
    complete(17,4,0);assert(failures==1&&cancelled==4);
    assert(!d->endpoint(d,1)->busy&&!a.queued&&!b.queued);
    a.bytes=d->caps.max_bytes+1;assert(!d->enqueue(d,129,&a));
    puts("PASS queued bulk DMA, short OUT, explicit ZLP, 513 requests, bounded returns and repeated reset");
}
static void composite(void){
    static const uint8_t id[]={18,1,0,2,0,0,0,64,0x34,0x12,1,0,0,1,0,0,0,2};
    static uint8_t fs[]={
        9,2,87,0,3,1,0,0xa0,50,
        9,4,0,0,2,0xff,0,0,0,
        7,5,0x81,2,64,0,0, 7,5,1,2,64,0,0,
        9,4,1,0,0,0xff,0,0,0,
        9,4,1,1,2,0xff,0,0,0,
        7,5,0x82,1,128,0,1, 7,5,2,1,128,0,1,
        9,4,2,0,2,0xff,0,0,0,
        7,5,0x83,3,16,0,1, 7,5,3,3,16,0,1};
    static uint8_t hs[sizeof fs];
    static const uint8_t second[]={9,2,18,0,1,7,0,128,10,9,4,0,0,0,255,0,0,0};
    const UsbDescriptor full[]={{fs,sizeof fs},{second,sizeof second}};
    const UsbDescriptor high[]={{hs,sizeof hs},{second,sizeof second}};
    UsbDeviceProfile p={id,full,high,2,arena,sizeof arena,arena,control,event};
    memcpy(hs,fs,sizeof fs);
    hs[22]=hs[29]=0;hs[23]=hs[30]=2;
    UsbDevicePort *d=usb_device_port();
    assert(d&&d->connect(d,0));
    regs[0x48/4]=0x50|(4<<10)|(1u<<19);
    regs[0x4c/4]=(2048u<<16)|5|(5u<<4);
    regs[0x50/4]=(1u<<25)|(3u<<26);
    regs[0x44/4]=1u<<8;
    start();d=usb_device_port();
    assert(d->caps.in==30&&d->caps.out==14&&d->caps.tx_fifos==3);
    assert(!d->configure(d,&p)); // connected to the opt-in enumeration profile
    assert(d->connect(d,0));
    fs[9]=0;assert(!d->configure(d,&p));fs[9]=9;
    fs[27]=129;assert(!d->configure(d,&p));fs[27]=1;
    fs[27]=4;assert(!d->configure(d,&p));fs[27]=1;
    fs[75]=129;assert(!d->configure(d,&p));fs[75]=131; // interface 0 already owns IN 1
    fs[5]=hs[5]=7;assert(!d->configure(d,&p));fs[5]=hs[5]=1;
    hs[23]=10;assert(!d->configure(d,&p));hs[23]=2;
    p.bytes=2*(512+128+64)-1;assert(!d->configure(d,&p));p.bytes++;
    p.arena++;assert(!d->configure(d,&p));p.arena--;
    hs[77]=65;assert(!d->configure(d,&p));hs[77]=16;
    unsigned words=d->caps.fifo_words;
    d->caps.fifo_words=100;assert(!d->configure(d,&p));d->caps.fifo_words=words;
    d->caps.tx_fifos=2;assert(!d->configure(d,&p));d->caps.tx_fifos=3;
    assert(!usb_read(0x24)&&!usb_read(0x104)); // rejected plans leave FIFO registers alone
    assert(d->configure(d,&p)&&d->connect(d,1));
    p.bytes=sizeof arena;
    irq(DWC_ENUM);assert(d->high);
    regs[DWC_SPEED/4]=(0x345u<<11)|(7u<<8);assert(d->frame(d)==0x345);
    setup(0x300,2,0x601,0);assert(usb_read(DWC_IN)&DWC_STALL);
    setup(0x300,2,0x400,0);assert(!(usb_read(DWC_CTL)&112));
    complete(0,1,0);assert((usb_read(DWC_CTL)&112)==64);
    irq(DWC_BUS_RESET);irq(DWC_ENUM);assert(!(usb_read(DWC_CTL)&112));
    request(0x680,0x200,255,64);
    assert(!memcmp(packet+64,hs,64));
    complete(0,1,0);assert((usb_read(DWC_IN+16)&127)==23&&!memcmp(packet+64,hs+64,23));
    request(0x680,0x700,255,64);assert(packet[65]==7&&packet[86]==64);
    complete(0,1,0);assert(!memcmp(packet+64,fs+64,sizeof fs-64));
    interrupted_control();
    request(0x1c0,0,200,64);assert(packet[127]==63);
    complete(0,1,0);assert(packet[64]==64&&packet[127]==127);
    complete(0,1,0);assert(!(usb_read(DWC_IN+16)&127));
    setup(0x240,0,0,65);memset(packet,42,64);complete(16,1,0);
    assert(!writes);packet[0]=43;complete(16,1,63);assert(writes==1);
    request(0x240,0,897,-1);
    setup(0x240,0,0,65);complete(16,1,5);assert(writes==1&&(usb_read(DWC_IN)&DWC_STALL));
    request(0x1c0,0,128,64);
    complete(0,1,0);assert(!dwc.zlp&&!dwc.tx);
    request(0x500,5,0,0);request(0x900,1,0,0);
    assert(d->configured==1&&events[USB_DEV_CONFIG]==1);
    test_ep0_open();
    setup(0x61c0,0,0,12);test_ep0_return();
    assert((usb_read(DWC_IN+16)&127)==5&&!memcmp(packet+64,"reply",5));
    complete(0,1,0);
    setup(0x6140,0,0,12);memcpy(packet,"source write",12);complete(16,1,52);
    test_ep0_return();assert(!(usb_read(DWC_IN+16)&127));complete(0,1,0);
    setup(0x61c0,0,0,12);request(0x880,0,1,1);test_ep0_return();
    assert((usb_read(DWC_IN+16)&127)==1&&packet[64]==1);complete(0,1,0);
    usb_class_unregister(&relay_source);
    puts("PASS DWC2 deferred EP0 IN/OUT and superseded response");
    setup(0x700,0x301,0x409,4);memcpy(packet,(uint8_t[]){4,3,65,0},4);
    complete(16,1,60);assert(writes==2);
    setup(0xc82,0,129,2);assert(usb_read(DWC_IN)&DWC_STALL);
    queued_bulk(d);
    const UsbDeviceEndpoint *in=d->endpoint(d,129),*out=d->endpoint(d,1);
    assert(in&&out&&in->size==512&&out->size==512&&!d->endpoint(d,2)&&!d->endpoint(d,0x91));
    assert(!d->submit(d,1,1)&&!d->submit(d,129,513));
    assert(d->submit(d,129,23)&&!d->submit(d,129,1)&&!d->connect(d,0));
    assert(usb_read(DWC_IN+32+20)==0xc0020000u);
    complete(1,1,0);assert(!in->busy&&key==129&&value==23);
    assert(d->submit(d,1,512));complete(17,1,505);assert(!out->busy&&key==1&&value==7);
    assert(d->submit(d,131,16)&&d->submit(d,3,16));complete(3,1,0);complete(19,1,0);
    assert(events[USB_DEV_COMPLETE]==4);
    setup(0x302,0,129,0);assert(in->halted&&!d->submit(d,129,0));
    setup(0x82,0,129,2);assert(packet[64]==1);
    setup(0x102,0,129,0);assert(!in->halted);
    setup(0xb01,1,1,0);assert(d->endpoint(d,2)&&!d->halt(d,2,1));
    setup(0xc82,0,130,2);assert(usb_word(packet+64)==0x234);
    setup(0xa81,0,1,1);assert(packet[64]==1);
    assert(d->submit(d,130,100)&&d->submit(d,2,128));
    complete(2,1,0);complete(18,1,0);assert(events[USB_DEV_COMPLETE]==6);
    assert(d->submit(d,2,128));irq(DWC_MISS_OUT);irq(DWC_NAK);
    complete(18,2,0);assert(events[USB_DEV_ERROR]==1&&key==2);
    assert(d->submit(d,1,512)&&d->submit(d,130,32));
    setup(0xb01,0,1,0);assert(dwc.pending&&in->size&&out->busy);
    assert(d->submit(d,131,4));complete(3,1,0);
    complete(2,64,0);assert(usb_read(dwc_reg(2))&DWC_DISABLE);
    complete(2,2,0);assert(usb.due&&dwc.pending);
    regs[DWC_RST/4]=DWC_RUN;clock_us=usb.due;irq(0);
    assert(!dwc.pending&&!d->endpoint(d,130)&&out->busy&&events[USB_DEV_CANCELLED]==1);
    assert(d->cancel(d,1));irq(DWC_NAK);complete(17,2,0);assert(!out->busy&&!usb.due);
    request(0x300,1,0,0);irq(DWC_SUSPEND);assert(!d->wake(d)&&!d->submit(d,129,0));
    clock_us+=5000;assert(d->wake(d)&&usb.due==clock_us+2000);
    irq(DWC_WAKE);assert(usb_read(DWC_CTL)&1);
    clock_us=usb.due;irq(0);assert(!usb.due&&!(usb_read(DWC_CTL)&1)&&!d->suspended);
    concurrent_stops(d);
    assert(d->connect(d,0));
    // Three 1024-byte transactions in both directions on alternate setting 1.
    hs[54]=hs[61]=0;hs[55]=hs[62]=20;
    hs[56]=2;assert(!d->configure(d,&p));hs[56]=1;
    hs[55]=26;assert(!d->configure(d,&p));hs[55]=20;
    hs[55]=18;assert(!d->configure(d,&p));hs[55]=20;
    assert(d->configure(d,&p)&&d->connect(d,1));irq(DWC_ENUM);
    request(0x500,1,0,0);request(0x900,1,0,0);setup(0xb01,1,1,0);
    assert(d->endpoint(d,130)->size==1024&&d->endpoint(d,130)->payload==3072);
    route_begin_kind(d,0,USB_PIPE_ISO,NULL);
    complete(18,1,3072-9);route_host_return();
    assert(usb_routes_idle(&routes)&&routes.result==USB_DEV_COMPLETE);
    route_begin_kind(d,1,USB_PIPE_ISO,arena+16384);route_pair_ready();
    complete(2,1,0);complete(2,1,0);route_pair_finished();
    puts("PASS DWC2 ISO two in-flight IN buffers, short OUT and incompatible intervals");
    assert(!d->submit(d,130,3073)&&d->submit(d,130,3072)&&d->submit(d,2,3072));
    assert(usb_read(dwc_reg(2)+16)==((3u<<29)|(3u<<19)|3072));
    assert(usb_read(dwc_reg(18)+16)==((3u<<19)|3072));
    complete(2,1,0);complete(18,1,17);assert(value==3055);
    assert(d->submit(d,130,1100)&&usb_read(dwc_reg(2)+16)==((2u<<29)|(2u<<19)|1100));
    complete(2,1,0);
    assert(d->connect(d,0));
    hs[53]=hs[60]=3;hs[55]=hs[62]=12; // alternate 1 now has double interrupt transactions
    assert(d->configure(d,&p)&&d->connect(d,1));irq(DWC_ENUM);
    request(0x500,1,0,0);request(0x900,1,0,0);setup(0xb01,1,1,0);
    assert(d->endpoint(d,130)->payload==2048&&d->submit(d,130,2048)&&d->submit(d,2,2048));
    assert(usb_read(dwc_reg(2)+16)==((2u<<29)|(2u<<19)|2048));
    assert(usb_read(dwc_reg(18)+16)==((2u<<19)|2048));
    complete(2,1,0);complete(18,1,1);assert(value==2047);
    puts("PASS high-bandwidth periodic DMA, SYNCH_FRAME, optional descriptor write and deferred TEST_MODE");
    regs[DWC_SPEED/4]=6;irq(DWC_BUS_RESET);irq(DWC_ENUM);
    request(0x500,1,0,0);request(0x900,1,0,0);assert(d->endpoint(d,1)->size==64);
    assert(d->submit(d,129,1));irq(DWC_BUS_RESET|DWC_IN_IRQ);
    assert(!d->configured&&!d->endpoint(d,129)&&!usb.due);
    request(0x500,1,0,0);request(0x900,1,0,0);
    regs[4/4]=4;
    irq(DWC_OTG);assert(usb_device_port()==d&&d->connected&&!d->configured&&events[USB_DEV_DETACH]==4&&!usb_read(4));
    request(0x500,1,0,0);request(0x900,1,0,0);
    UsbPipe old=usb_device_pipe(d,129);
    assert(old.owner&&d->submit(d,129,1)&&d->cancel(d,129));clock_us=usb.due;irq(0);
    assert(!usb_pipe_cancel(&old)&&!usb_device_pipe(d,129).owner);
    assert(!d->submit(d,1,64)&&!d->connect(d,1));
    assert(!usb_device_port()&&usb.phase==OFF&&usb_read(DWC_CTL)&DWC_DISCONNECT);
    puts("PASS USB composite, both speeds, alternate settings, multi-packet control, DMA, cancellation and wake");
}
