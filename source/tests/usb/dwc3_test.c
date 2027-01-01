// DWC3 peripheral register model. QEMU's DWC3 provides only the host.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static struct {uintptr_t base;unsigned irq,slot,in,out;} d3_port={0x10000,252,1,4,4};
static struct {const char *driver;} arm_device[2];
static uint64_t now,hz=1000000;
static uint64_t arm_ticks(void){return now;}
static _Alignas(4096) uint8_t pool[8192];
static int deny,route,cable=1;
static int d3_session(void){return cable;}
static void *arm_dma_pages(unsigned slot,unsigned pages){assert(slot==1&&pages==1);return deny?NULL:pool;}
static void arm_dma_free(void *p){assert(p==pool);}
static int arm_dma_window(const void *p,uint64_t bytes){
    uintptr_t off=(uintptr_t)p-(uintptr_t)pool;
    return off<sizeof pool&&bytes<=sizeof pool-off;
}
static int gic_route(unsigned id,int on){assert(id==252);if(deny)return 0;route=on;return 1;}
static unsigned regs[0xca00/4],producer,command,waiting;
#define REG(x) regs[(x)/4]
static unsigned read32(uintptr_t a){assert(a>=d3_port.base&&a-d3_port.base<sizeof regs);return REG(a-d3_port.base);}
static void write32(uintptr_t,unsigned);
#include "drivers/usb/dwc3/peripheral.h"
static void write32(uintptr_t a,unsigned v){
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
        if(cmd==D3_START){
            uintptr_t p=((uintptr_t)REG(off-4)<<32)|REG(off-8);
            assert(p==(uintptr_t)d3_trb(n)&&(d3_trb(n)->control&1));
            assert(REG(D3_ENABLE)&(1u<<n));
            v|=(n+1)<<16;
        }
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
static int control(void *ctx,const UsbSetup *s,uint8_t *p,unsigned cap){
    if(s->type==0x40&&cap==7)return p[6]==55?0:-1;
    if(s->type==0xc0&&cap>64){memset(p,42,64);return 64;}
    return -1;
}
static void start(UsbDevicePort *port){
    assert(port->connect(1)&&route&&!port->connected);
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
int main(void){
    uint8_t id[]={18,1,0,2,0,0,0,64,1,0,1,0,0,1,0,0,0,1};
    uint8_t fs[]={9,2,48,0,1,1,0,128,0,9,4,0,0,2,255,0,0,0,
                  7,5,1,2,64,0,0,7,5,129,2,64,0,0,
                  9,4,0,1,1,255,0,0,0,7,5,130,3,16,0,4};
    uint8_t hs[sizeof fs];memcpy(hs,fs,sizeof fs);
    hs[22]=hs[29]=0;hs[23]=hs[30]=2;
    UsbDescriptor low={fs,sizeof fs},high={hs,sizeof hs};
    UsbDeviceProfile profile={id,&low,&high,1,pool+4096,1088,NULL,control,NULL};
    deny=1;d3_attach();assert(!usb_device_port());deny=0;d3_attach();
    UsbDevicePort *p=usb_device_port();assert(p&&p->caps.in==14&&p->caps.out==14);
    profile.arena=pool;assert(!p->configure(&profile));profile.arena=pool+4096;
    profile.bytes--;assert(!p->configure(&profile));profile.bytes++;
    hs[44]=1;assert(!p->configure(&profile));hs[44]=3;
    assert(p->configure(&profile));
    REG(D3_STATUS)=D3_HALTED;REG(0xc110)=0x1000;
    assert(!p->connect(1));REG(0xc110)=0x2000;
    cable=0;assert(!p->connect(1));cable=1;
    deny=1;assert(!p->connect(1)&&!route);deny=0;
    start(p);
    setup(0x40,10,0,0,7);assert(d3_trb(0)->size==64);
    d3.page->control[6]=55;finish(0,57);status(1);
    setup(0xc0,10,0,0,100);
    assert(d3_trb(1)->size==64&&d3_trb(1)[1].size==0&&(d3_trb(1)->control&4));
    d3_trb(1)[1].control&=~1u;finish(1,0);status(0);
    setup(0,5,250,0,0);assert(d3.stage==D3_SETUP);
    puts("PASS DWC3 registry, role, arena, high-speed EP0, class OUT, chained IN and stall");
    UsbPipe out=usb_device_pipe(p,1),in=usb_device_pipe(p,129);
    assert(out.payload==512&&in.payload==512);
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
    assert(cancelled==2&&!p->endpoint(129)&&!usb_pipe_submit(&in,&b));
    assert(p->endpoint(130)->type==USB_PIPE_INTERRUPT&&REG(D3_ENABLE)==35);
    assert(p->submit(130,12));pump();finish(5,0);
    for(unsigned j=0;j<30;j++){
        for(unsigned i=0;i<20;i++)event(i&1?0x401:0x601);
        d3_service();assert(REG(D3_COUNT)==16&&d3.irq);pump();
    }
    assert(!p->suspended&&producer>512);
    puts("PASS DWC3 short bulk, END retirement, halt, interrupt alternate, stale pipe and ring wrap");
    assert(p->submit(130,16));pump();event(0x101);pump();
    assert(!p->configured&&!p->endpoint(130)&&!p->address&&REG(D3_ENABLE)==3);
    REG(D3_STATUS)=1;event(0x201);pump();assert(!p->high);
    setup(0,5,4,0,0);status(1);setup(0,9,1,0,0);status(1);
    assert(p->endpoint(129)->size==64);
    event(1);d3_service();assert(!d3_pending());now=d3.due;d3_service();
    assert(!route&&!p->connected&&usb_device_port()==p);
    start(p);
    out=usb_device_pipe(p,1);
    assert(usb_pipe_submit(&out,&a));d3_service();
    assert(waiting);now=d3.due;d3_service();
    assert(a.queued&&d3.phase==D3_STOPPING);
    now=d3.due;d3_service();
    assert(!a.queued&&cancelled==3&&!usb_device_port()&&!route);
    puts("PASS DWC3 active reset, full speed, disconnect, reconnect and command timeout");
    // A failed stop cannot return caller buffers. Recreate a fresh controller.
    d3=(struct D3Controller){0};d3f=(UsbFunction){0};waiting=0;
    d3_attach();p=usb_device_port();assert(p&&p->configure(&profile));
    start(p);assert(p->enqueue(1,&a));pump();
    REG(D3_COUNT)=D3_RING+4;assert(d3_irq(252));d3_service();
    REG(D3_STATUS)=0;now=d3.due;d3_service();
    assert(d3.phase==D3_FAULT&&a.queued&&!route&&!usb_device_port());
    puts("PASS DWC3 invalid event count and withheld DMA on missing halt");
}
