// Absolute deadlines. One observation per service pass. A delayed sample
// consumes missed periods instead of manufacturing a burst of zeroes.
#ifndef NATIVE_TIMED_SAMPLE_H
#define NATIVE_TIMED_SAMPLE_H
#include "units.h"
typedef struct {
    uint64_t start,next,step;
    unsigned left,count;
} SampleWindow;
static SampleWindow sample_window(uint64_t now,uint64_t rate,unsigned count){
    uint64_t step=ticks_for(rate,100,1000000);
    return (SampleWindow){now,now+step,step,count,0};
}
static int sample_take(SampleWindow *w,uint64_t now,uint64_t *late){
    if(!w->left||(int64_t)(now-w->next)<0)return 0;
    *late=now-w->next;
    uint64_t periods=1;
    if(*late>=w->step){
        periods+=*late/w->step;
        if(periods>w->left)periods=w->left;
    }
    w->count++;
    w->left-=periods;
    w->next+=periods*w->step;
    return 1;
}
#endif
