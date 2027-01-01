// NX64 programs and drivers all use the boot CPU's identity map.
#ifndef NATIVE_NX_RING0_H
#define NATIVE_NX_RING0_H
#include "image.h"
#include "core/memory/identity.h"
#include "core/memory/pages.h"
typedef struct {
    uint8_t *code,*data,*scratch,*top;
} NxSpace;
static unsigned nx_busy;
extern int nx_enter_shared(uint64_t entry,uint64_t top);
static void nx_release(NxSpace *s){
    if(s&&s->code){
        pages_put((uintptr_t)s->code);
        *s=(NxSpace){0};
    }
}
// One allocation holds text, data, optional driver scratch, then stack.
// The base is aligned to the largest alignment the compiler accepts.
static __attribute__((cold)) int nx_allocate(NxSpace *s,const uint8_t *code,unsigned bytes,unsigned entry,int scratch){
    if(!s||!code||bytes>NX_MAX||entry>=bytes)return 0;
    enum { span=NX_MAX/4096 };
    uint8_t *base=(uint8_t *)(uintptr_t)pages_aligned(3*span+scratch,0,span);
    if(!base)return 0;
    if(!identity_code(identity_root,(uintptr_t)base,NX_MAX)||!nx_unpack(base,code,bytes,entry)){
        pages_put((uintptr_t)base);
        return 0;
    }
    uint8_t *extra=base+2*NX_MAX;
    unsigned tail=NX_MAX+scratch*4096;
    __builtin_memset(extra,0,tail);
    *s=(NxSpace){.code=base,.data=base+NX_MAX,.scratch=scratch?extra:NULL,.top=extra+tail};
    return 1;
}
static int nx_call(NxSpace *s,unsigned entry){
    nx_busy=1;
    int rc=nx_enter_shared((uintptr_t)s->code+entry,(uintptr_t)s->top);
    nx_busy=0;
    return rc;
}
#endif
