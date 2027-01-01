#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include "core/engine.h"
typedef uint64_t UINT64;
typedef int (*IoStep)(void *,Engine *);
static struct {void *owner;} *pending_io,caller;
#include "core/work.h"

typedef struct {UINT64 due;int ready,calls;} Mock;
static int check(void *ctx,Engine *e){
    Mock *m=ctx;
    assert(!io_busy(m)&&io_busy(&m));
    m->calls++;
    if(m->ready)return IO_DONE;
    engine_due(e,m->due);
    return e->delay?IO_PENDING:IO_TIMEOUT;
}
static UINT64 pump(UINT64 now,UINT64 cap){
    Engine e={now,cap};
    io_advance(&e);
    return e.delay;
}
typedef struct {IoWork work,*wake;unsigned called,done;UINT64 end;} Waiting;
static int await_signal(void *ctx,Engine *e){
    Waiting *w=ctx;
    w->called++;
    if(w->done)return IO_DONE;
    if((int64_t)(w->end-e->now)<=0)return IO_TIMEOUT;
    e->delay=w->end-e->now;
    io_listen(&w->wake);
    return IO_PENDING;
}
static void directed(void){
    Waiting w[128]={0};
    for(unsigned i=0;i<128;i++){
        w[i].end=500+i;
        assert(io_submit(&w[i].work,await_signal,w+i,w+i));
    }
    assert(pump(1,1000)==499&&io_live()&&!io_work);
    for(unsigned n=2;n<250;n++)assert(pump(n,1000)==500-n);
    assert(io_busy(w)&&!io_submit(&w[0].work,await_signal,w,w));
    w[62].done=1;
    io_signal(&w[62].wake);
    io_signal(&w[62].wake);
    assert(!io_window(250,1000)&&!pump(250,1000));
    for(unsigned i=0;i<128;i++)assert(w[i].called==1+(i==62));
    assert(!w[62].wake&&!io_busy(w+62)&&io_window(250,1000)==250);
    assert(io_last==&w[127].work);
    io_signal(&w[127].wake);
    assert(io_last==&w[126].work&&pump(251,1000)==249&&io_last==&w[127].work);
    w[1].done=1;
    assert(!pump(501,1000)&&w[0].work.result==IO_TIMEOUT&&w[1].work.result==IO_DONE);
    assert(!w[0].wake&&!w[1].wake&&io_window(501,1000)==1);
    assert(!pump(700,1000)&&!io_live()&&!io_last);
    for(unsigned i=0;i<128;i++)assert(!w[i].wake&&w[i].called==2+(i==127));
    puts("PASS 128 parked owners, unrelated wakes, duplicate signal, expiry and reuse");
}
typedef struct {IoWork job;unsigned lane;uintptr_t irq;unsigned calls;} DeviceWait;
static int wait_edge(void *ctx,Engine *e){
    DeviceWait *d=ctx;
    d->calls++;
    if(d->irq)return IO_DONE;
    if((int64_t)(e->now-5)>=0)return IO_TIMEOUT;
    e->delay=5-e->now;
    io_listen(&io_slots[d->lane]);
    return IO_PENDING;
}
static void edges(void){
    DeviceWait a={.lane=WAKE_DISK},b={.lane=WAKE_GPU};
    assert(io_submit(&a.job,wait_edge,&a,&a)&&io_submit(&b.job,wait_edge,&b,&b));
    assert(pump(UINT64_MAX-1,10)==7);
    assert(pump(1,10)==4&&a.calls==1&&b.calls==1);
    a.irq+=2;
    io_post(1u<<a.lane);io_post(1u<<a.lane);
    assert(!io_window(2,10));
    assert(!pump(2,10)&&a.job.result==IO_DONE&&b.calls==1&&!io_slots[a.lane]);
    assert(!pump(5,10)&&b.job.result==IO_TIMEOUT&&!io_slots[b.lane]&&!io_live());
    assert(io_submit(&b.job,wait_edge,&b,&b)&&pump(1,10)==4);
    b.irq++;io_post(1u<<b.lane);
    assert(!pump(5,10)&&b.job.result==IO_DONE&&!io_slots[b.lane]&&!io_live());
    puts("PASS selective IRQ wake, TSC wrap, coalescing, timeout and boundary completion");
}
static void collisions(void){
    Waiting a[3]={0};
    unsigned char keys[3];
    // All three byte addresses share one owner bucket.
    _Alignas(8) unsigned char owner[3];
    for(unsigned i=0;i<3;i++){
        a[i].end=100;
        assert(io_submit(&a[i].work,await_signal,a+i,owner+i));
    }
    assert(pump(1,100)==99);
    for(unsigned i=0;i<3;i++){
        unsigned k=(i+1)%3;
        assert(io_busy(owner+k)&&!io_submit(&a[k].work,await_signal,a+k,keys+k));
        a[k].done=1;
        io_signal(&a[k].wake);
        assert(!pump(2,100)&&!io_busy(owner+k));
    }
    assert(!io_live()&&io_submit(&a[0].work,await_signal,a,owner+2));
    assert(!pump(3,100)&&!io_busy(owner+2));
    puts("PASS colliding owner pointers, out-of-order release and reuse");
}
static int wrap_wait(void *p,Engine *e){
    if(!engine_until(e,0))return IO_DONE;
    if(p)io_listen(NULL);
    return IO_PENDING;
}
static void wrap(void){
    IoWork w={0};
    for(unsigned parked=0;parked<=1;parked++){
        assert(io_submit(&w,wrap_wait,parked?&w:NULL,&w));
        assert(pump(UINT64_MAX-1,20)==2&&io_window(UINT64_MAX,20)==1);
        assert(!pump(0,20)&&w.result==IO_DONE&&!io_live());
    }
    puts("PASS exact zero deadline for runnable and parked work");
}
int main(void){
    collisions();
    wrap();
    edges();
    directed();
    IoWork a={0},b={0},c={0};
    Mock disk={.due=90},usb={.due=72},radio={.due=81};
    caller.owner=&disk;pending_io=&caller;
    assert(!io_submit(&a,check,&disk,&disk));
    pending_io=NULL;
    assert(io_submit(&a,check,&disk,&disk));
    assert(!io_submit(&a,check,&disk,&usb));
    assert(!io_submit(&b,check,&usb,&disk));
    assert(io_submit(&b,check,&usb,&usb));
    assert(io_submit(&c,check,&radio,&radio));
    assert(!io_window(60,99)&&pump(60,2)==2&&io_window(61,99)==11);
    assert(disk.calls==1&&usb.calls==1&&radio.calls==1);
    usb.ready=1;
    assert(!pump(72,100)&&b.result==IO_DONE&&!a.result&&!c.result);
    assert(!io_window(72,100)&&pump(72,100)==9&&io_window(73,100)==8);
    assert(!pump(81,100)&&c.result==IO_TIMEOUT&&usb.calls==2);
    assert(!pump(90,100)&&a.result==IO_TIMEOUT&&b.result==IO_DONE&&c.result==IO_TIMEOUT);
    assert(!io_work&&pump(98,100)==100&&disk.calls==5);
    puts("PASS independent I/O, same-owner exclusion, deadline ordering and exact-once completion");
    disk.due=6;usb.due=3;usb.ready=0;
    assert(io_submit(&b,check,&usb,&usb)&&io_submit(&a,check,&disk,&disk));
    assert(pump(UINT64_MAX-1,100)==5&&io_window(1,100)==2);
    assert(!pump(3,100)&&b.result==IO_TIMEOUT&&pump(3,100)==3);
    disk.ready=1;
    assert(!pump(6,100)&&a.result==IO_DONE&&!io_work);
    puts("PASS independent pending work across TSC wrap and completion on the timeout boundary");
    IoWork jobs[32]={0};
    Mock devices[32]={0};
    for(unsigned i=0;i<32;i++){
        devices[i].due=110+i;
        assert(io_submit(jobs+i,check,devices+i,devices+i));
        assert(!io_window(100,200));
        assert(pump(100,1)==1&&io_window(101,200)==9);
    }
    // A foreground turn has zero wait budget but must retain the next wake.
    assert(!pump(100,0)&&io_window(101,200)==9);
    devices[31].due=104;
    assert(pump(101,200)==3&&io_window(102,200)==2);
    devices[31].ready=1;
    assert(!pump(102,200)&&!io_window(102,200));
    assert(pump(102,200)==8&&io_window(103,200)==7);
    for(unsigned i=0;i<31;i++)devices[i].ready=1;
    assert(!pump(103,200)&&!io_work&&io_window(103,200)==200);
    puts("PASS 32-owner deadline reduction, earlier wake, removal and recheck");
}
