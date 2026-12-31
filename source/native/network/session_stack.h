// Allocate on the first usable lease, after firmware handoff. A keyed session
// keeps its larger stack even when the listener is paused. Keep the private
// stack across reconnects, outside the allocator's reusable page pool.
#pragma once
#include "../core/host.h"
#include "../core/continuation.h"
extern void on_stack(uint32_t,const uint8_t *,const void *,void *);
extern void lab_fault(void);
static void network_session(uint32_t ip,const uint8_t *keys,const void *seed){
    static uint64_t *base;
    static unsigned pages;
    // Two 192 KiB continuations, a shared 128 KiB SFTP frame and
    // 256 KiB for the dispatcher, TLS and driver callbacks.
    const unsigned required=keys?192:64;
    if(!base){
        pages=required;
        base=native_pages(pages);
        if(!base)return;
    }else if(required>pages)lab_fault();
    *base=IO_GUARD;
    on_stack(ip,keys,seed,base+pages*(4096/sizeof *base));
    if(*base!=IO_GUARD)lab_fault();
}
