// Use the production SysV continuation and completion gate. The mock
// device deliberately outlives the requester's first dispatcher turn.
#include <assert.h>
#include <stdio.h>
#include "core/continuation.h"
#include "services/console/offload.h"

void network_run(uint32_t ip,const void *k,const void *s){(void)ip;(void)k;(void)s;assert(0);}
static _Alignas(16) uint64_t stack[IO_STACK_PAGES*512],*saved;
static void (*callback)(void *);
static unsigned char *borrowed;
static int ready,pending,writes,drains,returned,inline_call;
static void complete(void){
    assert(callback&&!ready);
    callback(borrowed);
    callback=NULL;
    ready=1;
}
void lab_async(void (*fn)(void *),void *ptr){
    assert(!callback&&!ready&&pending);
    assert((uintptr_t)ptr-(uintptr_t)stack<sizeof stack);
    borrowed=ptr;callback=fn;
    if(inline_call)complete();
}
int lab_async_done(void){
    int done=ready;
    ready=0;
    return done;
}
void lab_async_drain(void){
    drains++;
    if(callback)complete();
    assert(ready&&borrowed[7]==42);
    ready=0;
}
static void write_byte(void *arg){
    unsigned char *p=arg;
    assert(p[7]==0);
    p[7]=42;writes++;
}
static void peer(void){
    unsigned char buffer[8]={0};
    offload_start(&pending,write_byte,buffer);
    while(!offload_ready(&pending))io_switch(&saved);
    assert(buffer[7]==42&&!pending);
    returned++;
    io_switch(&saved);
    assert(0);
}
static void start(void){
    assert(!pending&&!callback&&!ready);
    saved=io_frame(stack,peer);
    io_switch(&saved);
    assert(*stack==IO_GUARD);
}
int main(void){
    for(int already_done=0;already_done<2;already_done++){
        start();
        assert(pending&&!returned);
        if(already_done)complete();
        offload_drain(&pending);
        assert(!pending&&!callback&&!ready&&borrowed[7]==42);
    }
    start();
    for(int i=0;i<5;i++)assert(!offload_ready(&pending));
    assert(writes==2&&!returned);
    complete();
    assert(offload_ready(&pending)&&!pending);
    io_switch(&saved);
    assert(returned==1);
    inline_call=1;
    start();
    offload_drain(&pending);
    assert(writes==4&&returned==2&&drains==2);
    puts("PASS C offload, completion, disconnect before and after completion, stack reuse");
}
