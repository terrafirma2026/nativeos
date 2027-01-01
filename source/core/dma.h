// A single foreground writer owns each channel. Drivers match hardware
// tags before retirement. An interrupt alone cannot release storage.
#ifndef NATIVE_DMA_H
#define NATIVE_DMA_H
#include "engine.h"

// x86-64 WB buffers and UC device mappings. The driver supplies the
// OWN/cycle field or doorbell and the access width. Order stores before
// making work visible, including WC scanout frames. Neither barrier
// flushes posted MMIO writes or replaces cache maintenance.
#if defined(__aarch64__)
// The Pi uses normal non-cacheable memory for xHCI and its rings.
static inline void dma_release(void){__asm__ volatile("dmb oshst":::"memory");}
static inline void dma_acquire(void){__asm__ volatile("dmb oshld":::"memory");}
#elif defined(__arm__) && __ARM_ARCH >= 7
static inline void dma_release(void){__asm__ volatile("dmb oshst":::"memory");}
static inline void dma_acquire(void){__asm__ volatile("dmb osh":::"memory");}
#elif defined(__i386__) && !defined(__SSE2__)
// A locked operation orders DMA on pre-SSE2 systems.
static inline void dma_release(void){__asm__ volatile("lock; addl $0, (%%esp)":::"memory","cc");}
static inline void dma_acquire(void){dma_release();}
#else
static inline void dma_release(void){__asm__ volatile("sfence":::"memory");}
static inline void dma_acquire(void){__asm__ volatile("lfence":::"memory");}
#endif
static inline void dma_publish32(volatile uint32_t *reg,uint32_t value){
    dma_release();
    *reg=value;
}
static inline void dma_publish8(volatile uint8_t *reg,uint8_t value){
    dma_release();
    *reg=value;
}
static inline int dma_range32(const void *p,uint64_t bytes){
    uint64_t base=(uintptr_t)p;
    return base&&bytes&&base<UINT64_C(0x100000000)&&
        bytes<=UINT64_C(0x100000000)-base;
}

static inline int dma_span32(const void *p,uint64_t bytes){
    return !((uintptr_t)p&4095)&&dma_range32(p,bytes);
}

// The boot CPU checks the complete buffer before a device sees its address.
// Direct DMA pays no table walks. No per-packet or interrupt-path checks.
static struct {
    const char *mode;
    int (*allows)(uint16_t requester,uint64_t start,uint64_t end);
    int (*retire)(unsigned slot);
    uint32_t denied,last,mapped,failed,lost;
} dma_guard;
static inline int dma_access(uint32_t key,const void *p,uint64_t bytes){
    if(!dma_guard.allows)return 1;
    uint64_t a=(uintptr_t)p;
    if((key&0xff0000ffu)==0x80000000u&&a&&bytes&&bytes<=UINT64_MAX-a&&
       dma_guard.allows((uint16_t)(key>>8),a,a+bytes))return 1;
    dma_guard.last=key;
    dma_guard.denied++;
    return 0;
}

typedef struct {
    uint64_t end;
    uint32_t generation,pending;
} EngineChannel;
_Static_assert(sizeof(EngineChannel)==16,"fixed channel storage");
#define CHANNEL_DRAINING UINT32_C(0x80000000)
// Zero is reserved for untimed streams. Never expire a timed transfer
// early when the TSC sum lands exactly on the wrap boundary.
static inline uint64_t channel_deadline(uint64_t now,uint64_t delta){
    uint64_t due=now+delta;
    return due?due:1;
}
static inline uint32_t channel_pending(const EngineChannel *c){
    return c->pending&~CHANNEL_DRAINING;
}
static inline int channel_draining(const EngineChannel *c){
    return !!(c->pending&CHANNEL_DRAINING);
}
static inline int channel_busy(const EngineChannel *c){return c->pending!=0;}
static inline int channel_live(const EngineChannel *c){
    return c->pending&&c->pending<CHANNEL_DRAINING;
}
static inline uint32_t channel_ticket(const EngineChannel *c){
    return channel_busy(c)?c->generation:0;
}
static inline int channel_active(const EngineChannel *c,uint32_t ticket){
    return channel_live(c)&&ticket==c->generation;
}
// Begin reserves the first transfer. Zero deadline denotes a stream
// which waits for IRQs or an explicit stop. Selection stays with the owner.
static inline uint32_t channel_begin(EngineChannel *c,uint64_t end){
    if(channel_busy(c))return 0;
    if(!++c->generation)c->generation=1;
    c->end=end;c->pending=1;
    return c->generation;
}
static inline int channel_post_n(EngineChannel *c,uint32_t ticket,uint32_t n){
    if(!channel_active(c,ticket)||!n||n>=CHANNEL_DRAINING-c->pending)return 0;
    c->pending+=n;
    return 1;
}
static inline int channel_post(EngineChannel *c,uint32_t ticket){
    return channel_post_n(c,ticket,1);
}
static inline int channel_enqueue(EngineChannel *c){
    return channel_busy(c)?channel_post(c,c->generation):!!channel_begin(c,0);
}
static inline int channel_cancel(EngineChannel *c,uint32_t ticket){
    if(!channel_active(c,ticket))return 0;
    c->pending|=CHANNEL_DRAINING;
    return 1;
}
// Retire only confirmed hardware completions. A draining channel discards
// results and stays fenced even when its last transfer has retired.
static inline int channel_retire_n(EngineChannel *c,uint32_t ticket,uint32_t n){
    if(!n||n>channel_pending(c)||c->generation!=ticket)return 0;
    c->pending-=n;
    return !channel_draining(c);
}
static inline int channel_retire(EngineChannel *c,uint32_t ticket){
    return channel_retire_n(c,ticket,1);
}
// Only the owner can prove quiescence via drain, stop or controller reset.
// Preserve the generation so a stale ticket cannot alias the next launch.
static inline void channel_quiesce(EngineChannel *c){
    c->pending=0;c->end=0;
}
// A progress watchdog cannot re-enable a cancelled stream.
static inline int channel_arm(EngineChannel *c,uint64_t deadline){
    if(!channel_live(c)||!deadline)return 0;
    c->end=deadline;
    return 1;
}
static inline int channel_expired(const EngineChannel *c,uint64_t now){
    return channel_live(c)&&c->end&&(int64_t)(c->end-now)<=0;
}
static inline void channel_due(const EngineChannel *c,Engine *turn){
    if(channel_live(c))engine_due(turn,c->end);
}
#endif
