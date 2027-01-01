// Host-side contract model. Link the app as a separate translation unit.
// Uses Native's timer queue unchanged. No app calls inside the timer callback.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "native.h"
#include "core/timers/queue.h"

enum { MODEL_STATE_LIMIT=8 };
static struct {
    NativeTimer timer;
    NativeInstance self, ready;
    uint64_t now, due, granted;
    int active, entering, closing;
    char label[N_TEXT_MAX+1];
    void *state;
} slot;
static TimerQueue timers;
static uint64_t stamp(void){return slot.now;}

static void on_timer(NativeTimer *t,uint64_t late){
    (void)late;
    assert(t==&slot.timer && timers.dispatching && !slot.entering);
    slot.due=t->due;
    slot.ready=slot.self;
}
static int valid(NativeInstance id){
    return slot.active && slot.entering && !slot.closing && id==slot.self;
}
static int32_t text(NativeInstance id,const char *p,uint32_t n){
    if(!valid(id))return N_STALE;
    if(!(slot.granted&N_TEXT))return N_UNAVAILABLE;
    if(!p||n>N_TEXT_MAX)return N_INVALID;
    for(uint32_t i=0;i<n;i++)if(p[i]<' '||p[i]>'~')return N_INVALID;
    memcpy(slot.label,p,n);
    slot.label[n]=0;
    return N_OK;
}
static int32_t arm(NativeInstance id,uint64_t when){
    if(!valid(id))return N_STALE;
    if(!(slot.granted&N_ALARM))return N_UNAVAILABLE;
    // After a long stall a past deadline should still deliver once.
    if(!queue_set(&timers,slot.now,when,&slot.timer))return N_INVALID;
    slot.ready=0;
    return N_OK;
}
static const NativeServices api={
    sizeof api,N_APP_MAJOR,N_APP_MINOR,N_TEXT|N_ALARM,1000000,text,arm
};
static int compatible(const NativeAppInfo *a,const NativeServices *s){
    // Both records in this fixture have exact v1.0 extents.
    return a->bytes==sizeof(*a)&&s->bytes==sizeof(*s)&&!a->reserved&&
        a->major==s->major&&a->min_minor<=s->minor&&s->ticks_per_second&&
        !(a->required&~s->granted)&&a->state_bytes<=MODEL_STATE_LIMIT&&
        (!(a->required&N_TEXT)||s->set_text)&&(!(a->required&N_ALARM)||s->wake_at);
}
static int32_t dispatch(NativeInstance id,uint32_t kind,uint64_t now){
    if(!slot.active||slot.entering||id!=slot.self||timers.dispatching)return N_STALE;
    if(kind==N_TIMER){
        if(slot.ready!=id)return N_STALE;
        slot.ready=0;
    }
    if(kind==N_CLOSE){
        slot.closing=1;
        queue_cancel(&timers,&slot.timer);
        slot.ready=0;
    }
    NativeEvent ev={sizeof ev,kind,now,kind==N_TIMER?slot.due:0};
    slot.now=now;
    slot.entering=1;
    int32_t rc=native_app_step(&api,id,slot.state,&ev);
    slot.entering=0;
    if(kind==N_CLOSE||rc!=N_OK){
        slot.active=0;
        queue_cancel(&timers,&slot.timer);
        slot.ready=0;
        free(slot.state);
        slot.state=NULL;
    }
    return rc;
}
static void launch(NativeInstance id,uint64_t now){
    assert(!slot.active && !timers.head && id && compatible(&native_app_info,&api));
    memset(&slot,0,sizeof slot);
    slot.state=calloc(1,native_app_info.state_bytes);
    assert(slot.state && !((uintptr_t)slot.state&15));
    slot.granted=api.granted;
    slot.self=id;
    slot.timer.fire=on_timer;
    slot.active=1;
    assert(dispatch(id,N_OPEN,now)==N_OK);
}
static void check_versions(void){
    NativeAppInfo a=native_app_info;
    NativeServices s=api;
    assert(compatible(&a,&s));
    a.bytes--; assert(!compatible(&a,&s)); a=native_app_info;
    a.bytes=UINT32_MAX; assert(!compatible(&a,&s)); a=native_app_info;
    a.major++; assert(!compatible(&a,&s)); a=native_app_info;
    a.min_minor++; assert(!compatible(&a,&s)); a=native_app_info;
    a.reserved=1; assert(!compatible(&a,&s)); a=native_app_info;
    a.state_bytes++; assert(!compatible(&a,&s)); a=native_app_info;
    s.granted=N_TEXT; assert(!compatible(&a,&s)); s=api;
    s.bytes--; assert(!compatible(&a,&s)); s=api;
    s.bytes=UINT32_MAX; assert(!compatible(&a,&s)); s=api;
    s.minor++; assert(compatible(&a,&s));
    s.wake_at=NULL; assert(!compatible(&a,&s));
}
int main(void){
    check_versions();
    uint64_t rate=api.ticks_per_second;
    NativeInstance first=UINT64_C(0x100000001),second=UINT64_C(0x200000001);
    launch(first,0-rate);
    assert(!strcmp(slot.label,"0 s") && timers.head && !timers.head->due);
    assert(!queue_take(&timers,UINT64_MAX));
    assert(queue_take(&timers,0));
    slot.now=0;
    queue_run(&timers,stamp);
    assert(slot.ready==first && !strcmp(slot.label,"0 s"));
    assert(dispatch(first,N_TIMER,2*rate+15)==N_OK);
    assert(!strcmp(slot.label,"3 s") && timers.head && timers.head->due==3*rate);
    assert(dispatch(first,N_TIMER,2*rate+15)==N_STALE);
    assert(queue_take(&timers,3*rate));
    slot.now=3*rate;
    queue_run(&timers,stamp);
    assert(slot.ready && dispatch(first,N_CLOSE,3*rate)==N_OK);
    assert(!timers.head && !slot.ready && !slot.active && !slot.state);
    launch(second,500);
    assert(dispatch(first,N_TIMER,501)==N_STALE);
    slot.entering=1;
    assert(arm(first,502)==N_STALE && text(first,"x",1)==N_STALE);
    assert(text(second,"x",N_TEXT_MAX+1)==N_INVALID);
    assert(text(second,"\n",1)==N_INVALID && !strcmp(slot.label,"0 s"));
    slot.granted=0;
    assert(text(second,"x",1)==N_UNAVAILABLE && arm(second,502)==N_UNAVAILABLE);
    assert(!strcmp(slot.label,"0 s") && timers.head->due==500+rate);
    slot.granted=api.granted;
    assert(arm(second,500+(UINT64_C(1)<<63))==N_INVALID);
    assert(timers.head->due==500+rate);
    assert(arm(second,500)==N_OK && timers.head==&slot.timer && !slot.timer.next);
    slot.entering=0;
    assert(dispatch(second,N_CLOSE,500)==N_OK && !timers.head && !slot.active);
    printf("PASS app ABI, copy, late delivery, wrap, rearm, close, stale handles (state %u B)\n",
           native_app_info.state_bytes);
}
