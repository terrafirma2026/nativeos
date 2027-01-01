// A queued operation borrows its arguments on one parked peer stack.
// Only the primary peer may own the hardware dispatcher slot.
#pragma once
void lab_async(void (*)(void *),void *);
int lab_async_done(void);
void lab_async_drain(void);

static inline void offload_start(int *pending,void (*run)(void *),void *arg){
    *pending=1;
    lab_async(run,arg);
}
static inline int offload_ready(int *pending){
    if(!*pending)return 1;
    if(!lab_async_done())return 0;
    *pending=0;
    return 1;
}
static inline void offload_drain(int *pending){
    if(*pending)lab_async_drain();
    *pending=0;
}
