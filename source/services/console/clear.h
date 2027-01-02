#pragma once
#include <stddef.h>

// Large session objects include the entire suspended SSH stack. Volatile
// assembly keeps the wipe observable even when there is no subsequent read.
#if defined(__x86_64__) || defined(__i386__)
static inline void ssh_clear(void *p,size_t bytes){
    __asm__ volatile("rep stosb":"+D"(p),"+c"(bytes):"a"(0):"memory");
}
#else
#define ssh_clear sodium_memzero
#endif
