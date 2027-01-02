// Independent devices, delayed transfers and endpoint reuse without bus I/O.
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "core/timers/queue.h"
#include "drivers/usb/class.h"
typedef struct {unsigned retiring;UsbTransfer *active[32];} XSlot;
static int timer_after_ms(unsigned n,NativeTimer *t){t->due=n;return 1;}
static void timer_cancel(NativeTimer *t){t->due=0;}
static void usb_class_scan(unsigned id){(void)id;}
static void usb_class_free(void *p){free(p);}
static void desktop_bluetooth(void){}
static void wake(void *p){assert(p);}
static void *page(void *p,unsigned n){
    assert(p);
    size_t bytes=(n?n:1)*4096;
    void *a=aligned_alloc(4096,bytes);assert(a);
    return memset(a,0,bytes);
}
static int usb_class_queue(void *p,unsigned ep,UsbTransfer *t){
    XSlot *s=p;
    assert(!s->active[ep]);s->active[ep]=t;return 1;
}
#include "drivers/usb/classes/builtin.h"
static void done(UsbBinding *b,unsigned ep,unsigned n){
    XSlot *s=b->owner;UsbTransfer *t=s->active[ep];
    assert(t&&n<=t->bytes);s->active[ep]=NULL;
    t->done(t,USB_DEV_COMPLETE,n);
}
static void attach(UsbBinding *b,unsigned kind){
    b->allocate=page;b->wake=wake;
    UsbClass *d=usb_builtin_create(b,kind);
    assert(d);b->driver=d;d->bound=b;d->event(d,USB_CLASS_ATTACH);
    assert(d->bound==b);
}
static void drop(UsbBinding *b){
    usb_class_detach(b);
    XSlot *s=b->owner;
    for(int i=0;i<32;i++)if(s->active[i])done(b,i,0);
    assert(!b->pending);
    usb_jobs_release(b,free);free(b->builtin);
}
static unsigned packets,cancelled;
static void serial(Ch347 *c,unsigned i,enum UsbDeviceEvent event,const uint8_t *p,unsigned n){
    (void)c;(void)p;
    if(event==USB_DEV_CANCELLED)cancelled++;
    else{assert(event==USB_DEV_COMPLETE&&n==4&&i<4);packets++;}
}
static void bridges(void){
    XSlot a={0},b={0};
    UsbBinding x={.id=0x55dd1a86,.owner=&a,.mask=0x3380};
    for(unsigned ep=7;ep<=13;ep++)x.endpoint[ep]=(UsbClassEndpoint){512,ep==7?USB_PIPE_INTERRUPT:USB_PIPE_BULK,ep>=12};
    UsbBinding y=x;y.owner=&b;
    attach(&x,USB_CH347);attach(&y,USB_CH347);
    Ch347 *c=x.driver->context,*peer=y.driver->context;
    assert(c!=peer&&c->pipe[1]==0x84&&c->pipe[2]==6);
    for(unsigned i=0;i<4;i++){
        assert(ch347_transfer(c,i,(uint8_t[]){0,1,2,3},4,serial));
        assert(!ch347_transfer(c,i,NULL,4,serial));
    }
    assert(ch347_transfer(peer,3,NULL,4,serial));
    done(&x,8,4);done(&x,13,4);drop(&x);
    assert(packets==2&&cancelled==2&&peer->usb.bound==&y);
    done(&y,13,4);drop(&y);assert(packets==3&&cancelled==2);
}
static void fifo_done(Ft60xRequest *req,enum UsbDeviceEvent e,const uint8_t *p,unsigned n){
    assert(e==USB_DEV_COMPLETE&&!req->busy&&n==4);
    if(p)assert(*p==11);
    packets++;
}
static void fifo(void){
    static const uint8_t cfg[]={9,2,27,0,2,1,0,128,50,9,4,0,0,0,255,0,0,0,9,4,1,0,0,255,0,0,0};
    XSlot slot={0};
    UsbBinding b={.id=0x601f0403,.owner=&slot,.mask=60,.speed=3,.config=cfg};
    usb_mark(&b.available,0);usb_mark(&b.available,1);
    for(unsigned i=2;i<=5;i++)b.endpoint[i]=(UsbClassEndpoint){512,i==3?USB_PIPE_INTERRUPT:USB_PIPE_BULK,i>=4};
    attach(&b,usb_builtin_kind(b.id,cfg));
    Ft60x *f=b.driver->context;
    assert(f->state==FT60X_ATTACHED&&!b.pending&&ft60x_open(f));
    for(unsigned i=0;i<4;i++){
        uint8_t *p=slot.active[2]->data;
        assert(*p==i+1&&p[4]==(i<2?2:130)&&p[5]==(i&1?3:0));
        done(&b,2,20);
    }
    assert(f->state==FT60X_READY);
    Ft60xRequest rx={.bytes=4,.done=fifo_done},tx=rx;
    assert(ft60x_submit(f,130,&rx,NULL)&&ft60x_submit(f,2,&tx,(uint8_t[]){1,2,3,4}));
    assert(!ft60x_submit(f,130,&rx,NULL));
    done(&b,2,20);slot.active[5]->data[0]=11;
    done(&b,5,4);done(&b,4,4);drop(&b);assert(packets==5);
}
static void control_done(BtUsb *u,unsigned op){
    UsbBinding *b=u->usb.bound;
    assert(b->service&&usb_word(b->service->request.data)==op);
    UsbJob *j=b->service;b->service=NULL;
    usb_class_done(&j->request,USB_DEV_COMPLETE,j->request.bytes);
}
static void command(BtUsb *u,unsigned op){
    control_done(u,op);
    uint8_t reply[12]={14,4,1,op,op>>8,0};
    if(op==0x1009)reply[1]+=6;
    bt_usb_events(u,0,reply,1);
    bt_usb_events(u,0,reply+1,reply[1]+1);
}
static void discovery(void){
    XSlot s={0};UsbBinding b={.id=1,.owner=&s,.mask=56};
    for(unsigned i=3;i<6;i++)b.endpoint[i]=(UsbClassEndpoint){16,i==3?USB_PIPE_INTERRUPT:USB_PIPE_BULK,0};
    attach(&b,USB_BT);
    BtUsb *u=b.driver->context;
    command(u,0x0c03);command(u,0x1009);command(u,0x0c01);command(u,0x2001);
    bt_load(b.driver);assert(!strcmp(usb_builtin_status(b.driver),"Ready"));
    assert(u->radio.state==BT_READY&&bt_scan(&u->radio));
    assert(b.service->request.data[3]==1);
    command(u,0x200b);command(u,0x200c);
    uint8_t anon[]={0x3e,12,2,1,0,1,1,2,3,4,5,6,0,190};
    bt_usb_events(u,0,anon,sizeof anon);
    assert(u->radio.count==1&&!u->radio.peer[0].name[0]);
    uint8_t adv[]={0x3e,17,2,1,0,1,1,2,3,4,5,6,5,4,9,'a','b','c',190};
    adv[4]=4; // Scan response for the same address.
    for(unsigned i=0;i<sizeof adv;i++)bt_usb_events(u,0,adv+i,1);
    bt_usb_events(u,0,adv,sizeof adv);
    assert(u->radio.count==1&&!strcmp(u->radio.peer[0].name,"abc"));
    adv[12]=32;bt_usb_events(u,0,adv,sizeof adv);
    assert(u->radio.count==1&&bt_scan(&u->radio));command(u,0x200c);
    assert(u->radio.state==BT_READY);drop(&b);
}
static void intel_start(void){
    XSlot s={0};UsbBinding b={.id=0x0a2b8087,.owner=&s,.mask=56};
    for(unsigned i=3;i<6;i++)b.endpoint[i]=(UsbClassEndpoint){i==3?16:64,i==3?USB_PIPE_INTERRUPT:USB_PIPE_BULK,0};
    attach(&b,USB_BT);
    BtUsb *u=b.driver->context;
    control_done(u,0xfc05);
    uint8_t version[]={14,13,1,5,0xfc,0,0x37,12,0,6,0,0,0,0,0};
    bt_usb_events(u,0,version,sizeof version);
    control_done(u,0xfc0d);
    uint8_t boot[]={14,9,1,13,0xfc,0,0,0,0,16,0};
    bt_usb_events(u,0,boot,sizeof boot);
    assert(u->radio.state==BT_FIRMWARE&&u->radio.revision==16);
    // Miniature image with one aligned HCI record after the boot header.
    u->fw=(BtIntel){.size=648,.image=calloc(1,648),.ddc_size=3,.ddc=calloc(1,3)};
    u->fw.image[646]=1;u->fw.ddc[0]=2;
    u->radio.state=BT_LOADING;bt_fw_send(u);
    unsigned types[]={0,3,3,2,2,1};
    for(unsigned i=0;i<6;i++){
        assert(s.active[4]&&s.active[4]->data[3]==types[i]);
        done(&b,4,s.active[4]->bytes);
        memcpy(s.active[5]->data,(uint8_t[]){14,4,1,9,0xfc,0},6);
        done(&b,5,6);
    }
    assert(!b.service&&s.active[5]&&!u->fw.accepted);
    memcpy(s.active[5]->data,(uint8_t[]){255,5,6,0,9,0xfc,0},7);
    done(&b,5,7);
    assert(u->fw.accepted&&u->fw.booting&&!s.active[5]);
    control_done(u,0xfc01);
    memcpy(s.active[3]->data,(uint8_t[]){255,7,2,0,0,0,0,0,0},9);
    done(&b,3,9);
    command(u,0xfc8b);control_done(u,0xfc05);
    version[9]=0x23;bt_usb_events(u,0,version,sizeof version);
    assert(!u->fw.ddc&&!u->fw.image);
    command(u,0x0c03);command(u,0x1009);command(u,0x0c01);command(u,0x2001);
    assert(u->radio.state==BT_READY&&!u->timer.due);drop(&b);
}
#include "sim/fixture.h"
#include "drivers/usb/routes.h"
// Two identical external controllers, one pending receive and one removed.
static unsigned aborted;
static void relay_drop(UsbRelay *route,enum UsbDeviceEvent result,unsigned n){
    assert(!route->packet.queued&&result==USB_DEV_CANCELLED&&!n);aborted++;
}
static void answer(UsbBinding *b,unsigned op,const uint8_t *data,unsigned n){
    XSlot *s=b->owner;
    uint8_t *q=s->active[2]->data,*p=s->active[3]->data;
    assert(q[0]==op);
    p[0]=op|XU_ACK;p[1]=q[1];p[2]=q[2];p[3]=n;
    if(n)memcpy(p+4,data,n);
    done(b,2,s->active[2]->bytes);
    done(b,3,4+n);
}
static void routes_event(UsbClass *c,unsigned e){usb_routes_host(c->context,c,e);}
static void routing(UsbDevicePort *port,UsbBinding *transport){
    UsbRoutes session={0};
    UsbRoute map[3]={0};
    XSlot slot={0};
    UsbClass c={.id=0xee03cafe,.event=routes_event,.context=&session};
    UsbBinding b={.owner=&slot,.driver=&c,.allocate=page,.wake=wake,.mask=(1<<6)|(1<<7)|(1<<9)};
    b.endpoint[6]=b.endpoint[7]=(UsbClassEndpoint){64,USB_PIPE_BULK,2};
    b.endpoint[9]=(UsbClassEndpoint){3,USB_PIPE_INTERRUPT,2};
    assert(usb_class_register(&c));c.bound=&b;
    assert(!usb_routes_match(&b,1,port,map,3)&&!usb_routes_match(&b,2,port,map,2));
    assert(usb_routes_match(&b,2,port,map,3)==3);
    assert(map[0].target==1&&map[1].target==129&&map[2].target==130);
    map[2].target=129;
    assert(!usb_routes_start(&session,&c,port,map,3));
    map[2].target=130;b.endpoint[9].payload=4;
    assert(!usb_routes_start(&session,&c,port,map,3));
    b.endpoint[9].payload=3;b.endpoint[9].kind=USB_PIPE_ISO;
    assert(!usb_routes_start(&session,&c,port,map,3));
    b.endpoint[9].kind=USB_PIPE_INTERRUPT;
    assert(!b.pending&&!port->endpoint(port,1)->busy);
    assert(usb_routes_start(&session,&c,port,map,3));
    assert(b.pending==2&&slot.active[7]&&slot.active[9]);
    done(transport,2,5);
    usb_routes_device(&session,USB_DEV_INTERFACE);
    assert(!usb_routes_idle(&session)&&!c.bound&&!usb_class_find(c.id));
    // The host jobs can complete after unregister, without reaching the new alternate.
    done(&b,7,3);done(&b,9,3);
    answer(transport,XU_CANCEL,NULL,0);
    assert(usb_routes_idle(&session)&&session.result==USB_DEV_INTERFACE);
    assert(usb_class_register(&c));c.bound=&b;b.driver=&c;
    assert(usb_routes_start(&session,&c,port,map,3));
    done(transport,2,5);
    usb_class_detach(&b);
    assert(!usb_routes_idle(&session)&&session.result==USB_DEV_DETACH);
    answer(transport,XU_CANCEL,NULL,0);
    assert(usb_routes_idle(&session));
    drop(&b);
    puts("PASS dynamic interface routes, invalid maps, alternate change, late returns and source detach");
}
static void external(void){
    XSlot slot[3]={0};
    UsbBinding b[3]={0};
    _Alignas(64) uint8_t pools[2][192];
    UsbDescriptor tree={sim_config,sizeof sim_config};
    UsbDeviceProfile profile={.device=sim_device,.full=&tree,.count=1,.bytes=192};
    uint8_t caps[]={'X','U','D','C',1,12,6,0,2,0};
    UsbDevicePort *ports[2];
    for(unsigned i=0;i<3;i++){
        b[i].owner=&slot[i];b[i].mask=12;
        b[i].endpoint[2]=b[i].endpoint[3]=(UsbClassEndpoint){64,USB_PIPE_BULK,0};
        attach(b+i,USB_EXTERNAL_PORT);
        if(i==2)caps[4]++; // Reject incompatible firmware before registration.
        answer(b+i,XU_HELLO,caps,sizeof caps);
        if(i==2){assert(!b[i].driver);drop(b+i);break;}
        UsbDevicePort *p=ports[i]=i?usb_device_next(ports[0]):usb_device_port();
        assert(p&&p->generation&&!p->connected&&p->caps.fixed_config);
        profile.arena=pools[i];
        uint8_t alt[sizeof sim_config+9];
        memcpy(alt,sim_config,sizeof sim_config);
        memcpy(alt+sizeof sim_config,(uint8_t[]){9,4,0,1,0,255,0,0,0},9);
        alt[2]=sizeof alt;
        UsbDescriptor alternate={alt,sizeof alt};
        profile.full=&alternate;
        assert(!p->configure(p,&profile));
        profile.full=&tree;
        profile.bytes=191;assert(!p->configure(p,&profile));profile.bytes=192;
        assert(p->configure(p,&profile)&&p->connect(p,1));
        UsbTransfer *config=slot[i].active[2];
        assert(config->bytes==XU_BODY+sizeof sim_device+sizeof sim_config);
        assert(!memcmp(config->data+XU_BODY,sim_device,sizeof sim_device));
        assert(!memcmp(config->data+XU_BODY+sizeof sim_device,sim_config,sizeof sim_config));
        assert(!usb_device_pipe(p,1).owner);
        answer(b+i,XU_CONNECT,(uint8_t[]){1},1);
        assert(p->configured&&usb_device_pipe(p,129).data==pools[i]);
    }
    assert(!usb_device_next(ports[1]));
    routing(ports[1],b+1);
    UsbRelay a={0},other={0};
    UsbPipe old=usb_device_pipe(ports[0],1),live=usb_device_pipe(ports[1],1);
    assert(usb_relay_start(&a,old,usb_device_pipe(ports[0],129),relay_drop));
    assert(usb_relay_start(&other,live,usb_device_pipe(ports[1],129),relay_drop));
    drop(b);
    assert(aborted==1&&!usb_device_live(&old)&&usb_device_live(&live));
    // Complete the read on the wire after cancellation was submitted.
    // The relay must not start a write or return the packet twice.
    uint8_t id=slot[1].active[2]->data[XU_ID];
    done(b+1,2,5);
    assert(usb_relay_cancel(&other));
    uint8_t late[]={XU_TRANSFER|XU_ACK,1,id,3,0,0,42};
    memcpy(slot[1].active[3]->data,late,sizeof late);
    done(b+1,3,sizeof late);
    assert(aborted==1&&!other.sending&&other.packet.queued);
    answer(b+1,XU_CANCEL,NULL,0);
    assert(aborted==2&&!usb_relay_cancel(&other));
    UsbPipe target=usb_device_pipe(ports[1],129);
    assert(usb_relay_send(&a,target,sim_motion,sizeof sim_motion,relay_drop));
    assert(!usb_relay_send(&other,target,(uint8_t[]){9,9,9},3,relay_drop));
    assert(!memcmp(target.data,sim_motion,sizeof sim_motion));
    drop(b+1);assert(!usb_device_port());
    assert(aborted==3&&!usb_relay_send(&other,target,sim_motion,sizeof sim_motion,relay_drop));
    puts("PASS identical external controllers, negotiation, endpoint isolation, cancel and stale leases");
}
int main(void){
    bridges();fifo();discovery();intel_start();external();
    puts("PASS CH347T detach, FT601 duplex, BLE name merge and Intel RAM boot through DDC");
}
