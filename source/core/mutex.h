#ifndef NATIVE_MUTEX_H
#define NATIVE_MUTEX_H
#include <stddef.h>
// Core 0 only. A waiting caller keeps its queue node on its live stack.
typedef struct IoWaiter IoWaiter;
typedef struct { void *holder; IoWaiter *head,*tail; unsigned depth; } IoMutex;
void io_lock(IoMutex *m);
void io_unlock(IoMutex *m);
static inline int io_locked(const IoMutex *m){return m->holder!=NULL;}
#endif
