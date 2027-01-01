#include <assert.h>
#include <stdio.h>
#include "core/engine.h"
static int probe(void *ctx){return *(int *)ctx;}
int main(void){
    Engine e={0,100};
    engine_due(&e,10);engine_due(&e,5);engine_due(&e,2);
    assert(e.delay==2);
    e=(Engine){2,100};
    engine_due(&e,0);engine_due(&e,5);assert(e.delay==3);
    engine_due(&e,4);engine_due(&e,4);assert(e.delay==2);
    engine_due(&e,2);assert(!e.delay);
    assert(remaining(11,20,10)==0&&remaining(5,3,10)==3);
    assert(remaining(UINT64_MAX-1,100,10)==12);
    puts("PASS deadlines, ties, cancellation, earlier wake, expiry and wrap");

    int state=0,ready=7,failed=IO_FAILED;
    e=(Engine){50,100};
    assert(engine_poll(&e,probe,&state,85)==IO_PENDING&&e.delay==35);
    assert(engine_poll(&e,probe,&state,52)==IO_PENDING&&e.delay==2);
    assert(engine_poll(&e,probe,&ready,50)==7);
    assert(engine_poll(&e,probe,&failed,51)==IO_FAILED);
    assert(engine_poll(&e,probe,&state,50)==IO_TIMEOUT);
    e=(Engine){UINT64_MAX-1,100};
    assert(engine_poll(&e,probe,&state,0)==IO_PENDING&&e.delay==2);
    assert(engine_poll(&e,probe,&state,5)==IO_PENDING&&e.delay==2);
    puts("PASS independent completions, shared wake, timeout, boundary and wrap");
}
