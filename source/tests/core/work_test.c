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
int main(void){
    IoWork a,b,c;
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
    IoWork jobs[32];
    Mock devices[32]={0};
    for(unsigned i=0;i<32;i++){
        devices[i].due=110+i;
        assert(io_submit(jobs+i,check,devices+i,devices+i));
        assert(!io_window(100,200));
        assert(pump(100,1)==1&&io_window(101,200)==9);
    }
    devices[31].due=104;
    assert(pump(101,200)==3&&io_window(102,200)==2);
    devices[31].ready=1;
    assert(!pump(102,200)&&!io_window(102,200));
    assert(pump(102,200)==8&&io_window(103,200)==7);
    for(unsigned i=0;i<31;i++)devices[i].ready=1;
    assert(!pump(103,200)&&!io_work&&io_window(103,200)==200);
    puts("PASS 32-owner deadline reduction, earlier wake, removal and recheck");
}
