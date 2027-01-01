// Cooperative owners on the event core. No queue, stack or interrupt per owner.
#ifndef NATIVE_LIFECYCLE_H
#define NATIVE_LIFECYCLE_H
#include <stdint.h>
typedef struct {
    uint64_t ticks,previous;
    unsigned pid,calls,percent100;
} Activity;
typedef struct { Activity *owner; unsigned pid; } LifeScope;
static LifeScope life_current;
static uint64_t life_since;
static unsigned life_serial;

static inline void life_start(Activity *a){
    if(!++life_serial)++life_serial;
    *a=(Activity){.pid=life_serial};
}
// Nested callbacks charge just the innermost owner. A parked continuation
// leaves the core unowned until its original stack resumes.
static inline LifeScope life_switch(LifeScope next){
    LifeScope old=life_current;
    uint64_t now=LIFE_NOW();
    if(old.owner&&old.pid==old.owner->pid)old.owner->ticks+=now-life_since;
    life_since=now;
    life_current=next;
    return old;
}
static inline LifeScope life_enter(Activity *a){
    a->calls++;
    return life_switch((LifeScope){a,a->pid});
}
static inline void life_leave(LifeScope *outer){life_switch(*outer);}
#define LIFE_SCOPE(a) LifeScope outer_scope __attribute__((cleanup(life_leave)))=life_enter(a)
static inline void life_sample(Activity *a,uint64_t span){
    uint64_t work=a->ticks-a->previous;
    a->previous=a->ticks;
    a->percent100=work>=span?10000:(unsigned)(work*10000/span);
}
#endif
