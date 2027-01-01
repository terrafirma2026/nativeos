// Native's supported x86 target has 64-byte cache lines. Keep separate
// writers and DMA objects out of one another's lines.
#ifndef LAB_LINES_H
#define LAB_LINES_H
#include <stdint.h>
enum { CACHE_LINE=64 };
typedef struct { uint8_t *page; unsigned used; } LinePage;

// Controller-lifetime objects. Never cross a 4 KiB DMA boundary or share
// a last line with another allocation. The owner releases the entire page.
static inline void *line_take(LinePage *p,unsigned bytes){
    if(!p->page||((uintptr_t)p->page&4095)||!bytes||bytes>4096)return 0;
    unsigned span=(bytes+CACHE_LINE-1)&~(CACHE_LINE-1u);
    if((p->used&(CACHE_LINE-1))||p->used>4096-span)return 0;
    uint8_t *ptr=p->page+p->used;
    p->used+=span;
    return ptr;
}
#endif
