// Core 0 publishes to one always-awake consumer per mailbox.
#ifndef NATIVE_MAILBOX_H
#define NATIVE_MAILBOX_H
#include "page.h"
static inline void worker_publish(volatile uint32_t *p,unsigned offset,uint32_t word){
    __atomic_store_n(p+offset/4,word,__ATOMIC_RELEASE);
}
static inline int worker_ack(volatile uint32_t *p){
    return worker_identified(p)&&p[AP_ACK/4]==p[AP_SPEED/4];
}
// Validate the entire set before publishing the package request.
static int speed_post(unsigned ratio){
    if(performance_mode?(!ratio||ratio>100):(ratio<8||ratio>31))return 0;
    if(!worker_count)return performance_mode&&cpu_topology.count==1;
    if(!workers_complete())return 0;
    for(unsigned i=0;i<worker_count;i++)
        if(!worker_identified(speed_pages[i]))return 0;
    uint32_t word=(++speed_sequence<<8)|ratio;
    for(unsigned i=0;i<worker_count;i++)worker_publish(speed_pages[i],AP_SPEED,word);
    return 1;
}
#endif
