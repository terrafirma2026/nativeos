// No hardware dependencies, heap, queue or periodic tick. The caller owns
// each request. Fold deadlines into a single wake and probe each request once.
#ifndef NATIVE_ENGINE_H
#define NATIVE_ENGINE_H
#include <stdint.h>

typedef struct { uint64_t now,delay; } Engine;
static inline uint64_t remaining(uint64_t now,uint64_t cap,uint64_t due){
    if(!due)return cap;
    int64_t left=(int64_t)(due-now);
    if(left<=0)return 0;
    return (uint64_t)left<cap?(uint64_t)left:cap;
}
static inline void engine_due(Engine *e,uint64_t due){
    e->delay=remaining(e->now,e->delay,due);
}

// Shared vectors only hint at work. Acknowledge the sequence before reading
// device state, and give the driver one last check at the original deadline.
static inline int engine_event(Engine *e,uint64_t *seen,uint64_t seq,uint64_t end){
    uint64_t left=end-e->now;
    if(*seen!=seq||(int64_t)left<=0){
        *seen=seq;
        return 1;
    }
    if(left<e->delay)e->delay=left;
    return 0;
}

// Positive results belong to the driver. Zero means pending. A completion
// observed at the timeout boundary wins. Only the owner can reclaim DMA.
enum { IO_FAILED=-1, IO_TIMEOUT=-2, IO_PENDING=0, IO_DONE=1 };
typedef int (*Probe)(void *);
static inline int engine_poll(Engine *e,Probe probe,void *ctx,uint64_t end){
    int status=probe(ctx);
    if(status)return status;
    if((int64_t)(end-e->now)<=0)return IO_TIMEOUT;
    if(end-e->now<e->delay)e->delay=end-e->now;
    return IO_PENDING;
}
#endif
