#ifndef NATIVE_CONTINUATION_H
#define NATIVE_CONTINUATION_H
#include <stdint.h>

extern void io_switch(uint64_t **saved);
enum { IO_STACK_PAGES=8 };
#define IO_GUARD UINT64_C(0x49524f5443414552)

// Seed io_switch's six saved registers, return PC and SysV alignment slot.
// The caller supplies a 16-byte aligned stack. Entry must never return.
static inline uint64_t *io_frame_pages(uint64_t *base,unsigned pages,void (*entry)(void)){
    *base=IO_GUARD;
#if defined(__aarch64__)
    // AAPCS64 callee-saved pairs x19..x30, including the return address.
    uint64_t *sp=base+pages*512-12;
    for(unsigned i=0;i<11;i++)sp[i]=0;
    sp[11]=(uintptr_t)entry;
    return sp;
#elif defined(__i386__)
    // Four saved words, return PC and a four-byte dummy return address.
    uint32_t *words=(uint32_t *)(base+pages*512)-6;
    for(unsigned i=0;i<4;i++)words[i]=0;
    words[4]=(uintptr_t)entry;
    return (uint64_t *)words;
#else
    uint64_t *sp=base+pages*4096/sizeof(*base)-8;
    for(unsigned i=0;i<8;i++)sp[i]=0;
    sp[6]=(uintptr_t)entry;
    return sp;
#endif
}
static inline uint64_t *io_frame(uint64_t *base,void (*entry)(void)){
    return io_frame_pages(base,IO_STACK_PAGES,entry);
}
#endif
