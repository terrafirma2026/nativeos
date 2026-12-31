// USB device register harness. QEMU's raspi4b DWC2 only models the host.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
enum { OFF,INPUT };
static struct {unsigned phase,due;} usb;
static struct {unsigned usb_irq,usb_vid,usb_pid;} hw={.usb_irq=105};
static struct {const char *driver;} pi_device[1];
static unsigned pi_controller,irqs;
static uint8_t packet[1024] __attribute__((aligned(64)));
static uint8_t arena[65536] __attribute__((aligned(64)));
static uint64_t clock_us,hz=1000000;
static uint64_t pi_ticks(void){return clock_us;}
static int dwc_dma_range(uint8_t *p,unsigned n){return !n||((uintptr_t)p-(uintptr_t)arena<=sizeof arena&&n<=sizeof arena-(p-arena));}
#define NATIVE_PI 1
static uint32_t regs[0xd00/4];
static uint32_t usb_read(unsigned off){return regs[off/4];}
static void usb_write(unsigned off,uint32_t v){
    if(off==4||off==0x14||(off>=0x900&&(off&31)==8))regs[off/4]&=~v;
    else regs[off/4]=v;
}
static void gic_enable(unsigned n){assert(n==105);irqs++;}
static void usb_schedule(unsigned phase,unsigned us){usb.phase=phase;usb.due=us;}
static unsigned rx_prepare,rx_complete;
static uint32_t dwc_dma(uint8_t *p,unsigned n,int receive){
    if(p==packet||p==packet+64)assert(receive==(p==packet));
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
static void pi_log(const char *s){(void)s;}
#include "drivers/usb/dwc2_device.h"
static void irq(unsigned status){
    regs[DWC_STATUS/4]=status;
    dwc_device_step();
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
    dwc_device_start();
    assert(usb.phase==DWC_ROLE&&usb.due);
    regs[DWC_RST/4]=1u<<31;
    dwc_device_step();
    assert(usb.phase==DWC_RESET&&usb.due);
    regs[DWC_RST/4]=1u<<31;
    dwc_device_step();
    assert(usb.phase==DWC_READY&&!usb.due&&pi_device[0].driver);
}
static void composite(void);
int main(void){
    regs[0x48/4]=0x15; // host-only
    dwc_device_start();assert(usb.phase==OFF);
    regs[0x48/4]=0x50;
    dwc_device_start();dwc_device_step();
    assert(!usb.due&&!irqs&&!pi_device[0].driver);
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
    regs[DWC_STATUS/4]=DWC_BUS_RESET|DWC_OUT_IRQ;
    dwc_device_step();
    assert(!udc.port.configured&&!udc.port.address&&!(usb_read(DWC_CFG)&(127u<<4)));
    composite();
    puts("PASS DWC2 device role, timeout, idle disconnect, EP0 enumeration, stalls and bus reset");
}

static unsigned events[USB_DEV_DETACH+1],key,value,writes;
static void event(void *ctx,enum UsbDeviceEvent e,unsigned k,unsigned v){
    assert(ctx==arena);
    events[e]++;key=k;value=v;
}
static int control(void *ctx,const UsbSetup *r,uint8_t *data,unsigned cap){
    assert(ctx==arena);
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
    UsbDeviceTransfer a={.data=arena+8192,.bytes=4096,.done=done};
    UsbDeviceTransfer b={.data=arena+12288,.bytes=600,.done=done};
    UsbDeviceTransfer c={.data=arena+16384,.bytes=0,.done=done};
    assert(!d->enqueue(1,&b)&&!d->enqueue(1,&c));
    b.data++;assert(!d->enqueue(129,&b));b.data--;
    rx_prepare=rx_complete=0;
    UsbPipe pipe=usb_device_pipe(d,129);
    assert(pipe.address==129&&pipe.kind==USB_PIPE_BULK&&!usb_pipe_submit(&pipe,&a));
    pipe=usb_pipe_region(pipe,a.data,4096);
    assert(!usb_pipe_submit(&pipe,&b));
    assert(usb_pipe_submit(&pipe,&a)&&!usb_pipe_submit(&pipe,&a)&&!d->enqueue(1,&a));
    assert(d->enqueue(129,&b)&&d->enqueue(129,&c)&&!d->submit(129,0));
    unsigned reg=dwc_reg(1);
    assert(usb_read(reg+16)==((8u<<19)|4096)&&usb_read(reg+20)==0xc0022000);
    complete(1,1,0);assert(completed==1&&actual==4096&&!a.queued&&b.queued);
    assert(usb_read(reg+16)==((2u<<19)|600)&&usb_read(reg+20)==0xc0023000);
    complete(1,1,0);assert(actual==600&&usb_read(reg+16)==1u<<19);
    complete(1,1,0);assert(completed==3&&!actual&&!d->endpoint(129)->busy);
    assert(!rx_prepare&&!rx_complete);
    assert(d->enqueue(1,&a)&&rx_prepare==4096&&!rx_complete);
    complete(17,1,3040);assert(actual==1056&&rx_complete==actual);
    b.bytes=1024;
    pipe=usb_device_pipe(d,1);
    assert(d->enqueue(1,&a)&&d->enqueue(1,&b)&&usb_pipe_cancel(&pipe));
    assert(!d->enqueue(1,&b));irq(DWC_NAK);complete(17,2,0);
    assert(cancelled==2&&!a.queued&&!b.queued&&!d->endpoint(1)->busy);
    // Cross the former limit and an 8-bit counter boundary. No payload pool is reserved.
    enum { COUNT=513 };
    UsbDeviceTransfer list[COUNT]={0};
    for(unsigned k=0;k<COUNT;k++){
        list[k].data=arena+16384+k*64;list[k].bytes=1;list[k].done=ordered;
        assert(d->enqueue(129,&list[k]));
    }
    irq(DWC_BUS_RESET|DWC_IN_IRQ);
    assert(returned==USB_CALLBACK_BUDGET&&!d->configured&&!d->connect(0));
    assert(list[returned].queued&&udc.returns.first->first==&list[returned]);
    complete(1,1,0);assert(completed==4);
    irq(DWC_ENUM);request(0x500,5,0,0);request(0x900,1,0,0);
    // The same endpoint preserves order across reset. Another endpoint
    // gets its callback on this turn even with hundreds of old requests.
    assert(d->enqueue(1,&a));complete(17,1,0);
    assert(!a.queued&&actual==4096&&returned<COUNT);
    assert(!d->enqueue(129,&list[COUNT-1])&&d->enqueue(129,&b));
    complete(1,1,0);assert(b.queued&&!d->endpoint(129)->busy);
    assert(d->enqueue(1,&a));irq(DWC_BUS_RESET);
    assert(returned<COUNT&&!a.queued&&cancelled==3&&!d->connect(0));
    for(unsigned turns=0;udc.returns.first;turns++){
        assert(turns<COUNT);
        unsigned before=returned;
        usb_dispatch(&udc.returns);
        assert(returned-before<=USB_CALLBACK_BUDGET);
    }
    assert(returned==COUNT&&!udc.returns.last&&completed==6&&actual==1024&&cancelled==3);
    assert(!a.queued&&!b.queued&&d->connect(0)&&d->connect(1));
    irq(DWC_ENUM);request(0x500,5,0,0);request(0x900,1,0,0);
    assert(d->enqueue(1,&a)&&d->enqueue(1,&b));
    complete(17,4,0);assert(failures==1&&cancelled==4);
    assert(!d->endpoint(1)->busy&&!a.queued&&!b.queued);
    a.bytes=d->caps.max_bytes+1;assert(!d->enqueue(129,&a));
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
    assert(d&&d->connect(0));
    regs[0x48/4]=0x50|(4<<10)|(1u<<19);
    regs[0x4c/4]=(2048u<<16)|5|(5u<<4);
    regs[0x50/4]=(1u<<25)|(3u<<26);
    regs[0x44/4]=1u<<8;
    start();d=usb_device_port();
    assert(d->caps.in==30&&d->caps.out==14&&d->caps.tx_fifos==3);
    assert(!d->configure(&p)); // connected to the opt-in enumeration profile
    assert(d->connect(0));
    fs[9]=0;assert(!d->configure(&p));fs[9]=9;
    fs[27]=129;assert(!d->configure(&p));fs[27]=1;
    fs[27]=4;assert(!d->configure(&p));fs[27]=1;
    hs[23]=10;assert(!d->configure(&p));hs[23]=2;
    p.bytes=1024;assert(!d->configure(&p));p.bytes=sizeof arena;
    p.arena++;assert(!d->configure(&p));p.arena--;
    hs[77]=65;assert(!d->configure(&p));hs[77]=16;
    unsigned words=d->caps.fifo_words;
    d->caps.fifo_words=100;assert(!d->configure(&p));d->caps.fifo_words=words;
    assert(d->configure(&p)&&d->connect(1));
    irq(DWC_ENUM);assert(d->high);
    regs[DWC_SPEED/4]=(0x345u<<11)|(7u<<8);assert(d->frame()==0x345);
    setup(0x300,2,0x601,0);assert(usb_read(DWC_IN)&DWC_STALL);
    setup(0x300,2,0x400,0);assert(!(usb_read(DWC_CTL)&112));
    complete(0,1,0);assert((usb_read(DWC_CTL)&112)==64);
    irq(DWC_BUS_RESET);irq(DWC_ENUM);assert(!(usb_read(DWC_CTL)&112));
    request(0x680,0x200,255,64);
    assert(!memcmp(packet+64,hs,64));
    complete(0,1,0);assert((usb_read(DWC_IN+16)&127)==23&&!memcmp(packet+64,hs+64,23));
    request(0x680,0x700,255,64);assert(packet[65]==7&&packet[86]==64);
    request(0x1c0,0,200,64);assert(packet[127]==63);
    complete(0,1,0);assert(packet[64]==64&&packet[127]==127);
    complete(0,1,0);assert(!(usb_read(DWC_IN+16)&127));
    setup(0x240,0,0,65);memset(packet,42,64);complete(16,1,0);
    assert(!writes);packet[0]=43;complete(16,1,63);assert(writes==1);
    request(0x240,0,897,-1);
    setup(0x240,0,0,65);complete(16,1,5);assert(writes==1&&(usb_read(DWC_IN)&DWC_STALL));
    request(0x1c0,0,128,64);
    complete(0,1,0);assert(!dwc.zlp&&dwc.sent==128);
    request(0x500,5,0,0);request(0x900,1,0,0);
    assert(d->configured==1&&events[USB_DEV_CONFIG]==1);
    setup(0x700,0x301,0x409,4);memcpy(packet,(uint8_t[]){4,3,65,0},4);
    complete(16,1,60);assert(writes==2);
    setup(0xc82,0,129,2);assert(usb_read(DWC_IN)&DWC_STALL);
    queued_bulk(d);
    const UsbDeviceEndpoint *in=d->endpoint(129),*out=d->endpoint(1);
    assert(in&&out&&in->size==512&&out->size==512&&!d->endpoint(2)&&!d->endpoint(0x91));
    assert(!d->submit(1,1)&&!d->submit(129,513));
    assert(d->submit(129,23)&&!d->submit(129,1)&&!d->connect(0));
    assert(usb_read(DWC_IN+32+20)==0xc0020000u);
    complete(1,1,0);assert(!in->busy&&key==129&&value==23);
    assert(d->submit(1,512));complete(17,1,505);assert(!out->busy&&key==1&&value==7);
    assert(d->submit(131,16)&&d->submit(3,16));complete(3,1,0);complete(19,1,0);
    assert(events[USB_DEV_COMPLETE]==4);
    setup(0x302,0,129,0);assert(in->halted&&!d->submit(129,0));
    setup(0x82,0,129,2);assert(packet[64]==1);
    setup(0x102,0,129,0);assert(!in->halted);
    setup(0xb01,1,1,0);assert(d->endpoint(2)&&!d->halt(2,1));
    setup(0xc82,0,130,2);assert(usb_word(packet+64)==0x234);
    setup(0xa81,0,1,1);assert(packet[64]==1);
    assert(d->submit(130,100)&&d->submit(2,128));
    complete(2,1,0);complete(18,1,0);assert(events[USB_DEV_COMPLETE]==6);
    assert(d->submit(2,128));irq(DWC_MISS_OUT);irq(DWC_NAK);
    complete(18,2,0);assert(events[USB_DEV_ERROR]==1&&key==2);
    assert(d->submit(1,512)&&d->submit(130,32));
    setup(0xb01,0,1,0);assert(dwc.pending&&in->size&&out->busy);
    assert(d->submit(131,4));complete(3,1,0);
    complete(2,64,0);assert(usb_read(dwc_reg(2))&DWC_DISABLE);
    complete(2,2,0);assert(usb.due&&dwc.pending);
    regs[DWC_RST/4]=DWC_RUN;clock_us=usb.due;irq(0);
    assert(!dwc.pending&&!d->endpoint(130)&&out->busy&&events[USB_DEV_CANCELLED]==1);
    assert(d->cancel(1));irq(DWC_NAK);complete(17,2,0);assert(!out->busy&&!usb.due);
    request(0x300,1,0,0);irq(DWC_SUSPEND);assert(!d->wake()&&!d->submit(129,0));
    clock_us+=5000;assert(d->wake()&&usb.due==clock_us+2000);
    irq(DWC_WAKE);assert(usb_read(DWC_CTL)&1);
    clock_us=usb.due;irq(0);assert(!usb.due&&!(usb_read(DWC_CTL)&1)&&!d->suspended);
    request(0x900,7,0,0);assert(d->configured==7&&!d->endpoint(1)&&!d->wakeup);
    assert(d->connect(0));
    // Three 1024-byte transactions in both directions on alternate setting 1.
    hs[54]=hs[61]=0;hs[55]=hs[62]=20;
    hs[56]=2;assert(!d->configure(&p));hs[56]=1;
    hs[55]=26;assert(!d->configure(&p));hs[55]=20;
    hs[55]=18;assert(!d->configure(&p));hs[55]=20;
    assert(d->configure(&p)&&d->connect(1));irq(DWC_ENUM);
    request(0x500,1,0,0);request(0x900,1,0,0);setup(0xb01,1,1,0);
    assert(d->endpoint(130)->size==1024&&d->endpoint(130)->payload==3072);
    assert(!d->submit(130,3073)&&d->submit(130,3072)&&d->submit(2,3072));
    assert(usb_read(dwc_reg(2)+16)==((3u<<29)|(3u<<19)|3072));
    assert(usb_read(dwc_reg(18)+16)==((3u<<19)|3072));
    complete(2,1,0);complete(18,1,17);assert(value==3055);
    assert(d->submit(130,1100)&&usb_read(dwc_reg(2)+16)==((2u<<29)|(2u<<19)|1100));
    complete(2,1,0);
    assert(d->connect(0));
    hs[53]=hs[60]=3;hs[55]=hs[62]=12; // alternate 1 now has double interrupt transactions
    assert(d->configure(&p)&&d->connect(1));irq(DWC_ENUM);
    request(0x500,1,0,0);request(0x900,1,0,0);setup(0xb01,1,1,0);
    assert(d->endpoint(130)->payload==2048&&d->submit(130,2048)&&d->submit(2,2048));
    assert(usb_read(dwc_reg(2)+16)==((2u<<29)|(2u<<19)|2048));
    assert(usb_read(dwc_reg(18)+16)==((2u<<19)|2048));
    complete(2,1,0);complete(18,1,1);assert(value==2047);
    puts("PASS high-bandwidth periodic DMA, SYNCH_FRAME, optional descriptor write and deferred TEST_MODE");
    regs[DWC_SPEED/4]=6;irq(DWC_BUS_RESET);irq(DWC_ENUM);
    request(0x500,1,0,0);request(0x900,1,0,0);assert(d->endpoint(1)->size==64);
    assert(d->submit(129,1));irq(DWC_BUS_RESET|DWC_IN_IRQ);
    assert(!d->configured&&!d->endpoint(129)&&!usb.due);
    request(0x500,1,0,0);request(0x900,1,0,0);
    regs[4/4]=4;
    irq(DWC_OTG);assert(d->connected&&!d->configured&&events[USB_DEV_DETACH]==4&&!usb_read(4));
    request(0x500,1,0,0);request(0x900,1,0,0);
    assert(d->submit(129,1)&&d->cancel(129));clock_us=usb.due;irq(0);
    assert(!d->submit(1,64)&&!d->connect(1));
    assert(!usb_device_port()&&usb.phase==OFF&&usb_read(DWC_CTL)&DWC_DISCONNECT);
    puts("PASS USB composite, both speeds, alternate settings, multi-packet control, DMA, cancellation and wake");
}
