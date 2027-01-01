// Boot CPU side of a hardware queue. Only the persistent owner is shared
// with its worker. The waiting client's reply record stays on its own stack.
#ifndef NATIVE_PORT_H
#define NATIVE_PORT_H
#include "../owner.h"
#include "mailbox.h"
typedef struct {
    QueueOwner *owner;
    uint64_t end;
    uint32_t ticket;
} OwnerReply;

// The sole producer reserves the device and fills its command before post.
// Check ICR availability before publishing either counter. A declined post
// cannot be picked up by a racing interrupt or by another queue's wake.
static inline int owner_post(QueueOwner *p,OwnerReply *reply,uint64_t end){
    volatile uint32_t *page=p->page;
    if(!page||(!reply&&!p->late_irq)||owner_busy(p))return 0;
    int kick=page[AP_HINT/4]==UINT32_MAX;
    if(kick&&!speed_icr_idle())return 0;
    if(reply){
        uint32_t ticket=owner_word(&p->request)+1;
        *reply=(OwnerReply){p,end,ticket};
        owner_publish(&p->request,ticket);
    }else owner_publish(&p->review,1);
    worker_publish(page,AP_QUEUE_REQ,page[AP_QUEUE_REQ/4]+1,kick);
    return 1;
}
// A missed late IRQ must not force the boot CPU to consume a worker CQ.
// Request one owner-side check, without posting another hardware command
// or replacing the original ticket and result.
static inline int owner_recheck(QueueOwner *p){
    return owner_post(p,NULL,0);
}
static inline int owner_replied(const OwnerReply *r){
    return owner_word(&r->owner->done)==r->ticket;
}
static int owner_join(void *ctx,Engine *turn){
    const OwnerReply *r=ctx;
    if(owner_word(&r->owner->request)!=r->ticket)return IO_FAILED;
    if(owner_replied(r))return r->owner->result;
    int64_t left=(int64_t)(r->end-turn->now);
    if(left<=0)return IO_TIMEOUT;
    if((uint64_t)left<turn->delay)turn->delay=left;
    return IO_PENDING;
}
#endif
