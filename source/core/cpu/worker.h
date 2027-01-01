// Shared layout in each secondary processor's private 4 KiB page. The
// command shares a monitored cache line with the speed request. The reply
// starts on a separate line, with one writer and a sequence counter.
#ifndef LAB_WORKER_H
#define LAB_WORKER_H
#include <stdint.h>
#include <stddef.h>
#include "page.h"
#include "../memory/lines.h"
#include "../timers/queue.h"
#include "samples.h"
typedef struct {
    uint32_t seq, ack, active, last, value, index;
    uint64_t started, elapsed, samples, worst, busy;
} Worker;
// The queue and FIR history have one writer and stay in the private page.
typedef struct {
    uint32_t history[4];
    TimerQueue queue;
    NativeTimer stop;
    uint64_t alarm;
    uint32_t irq;
    volatile uint32_t expired;
} WorkerPrivate;
_Static_assert(sizeof(Worker)==CACHE_LINE && JOB_REPLY%CACHE_LINE==0,"one reply line");
_Static_assert(JOB_REPLY+offsetof(Worker,ack)==JOB_ACK,"assembly reads worker acknowledgement");
_Static_assert(AP_TIMER_COUNT%8==0&&AP_QUEUE_IRQ==AP_TIMER_COUNT+4,"paired IRQ snapshot");
_Static_assert(AP_SPEED%CACHE_LINE==0&&JOB_REQUEST==AP_SPEED+4&&
               AP_QUEUE_REQ+4<=AP_SPEED+AP_MONITOR_BYTES,"requests outside monitored range");
_Static_assert(AP_ACK%CACHE_LINE==0&&AP_QUEUE_SEEN+4<=JOB_REPLY,"reply overlap");
_Static_assert(JOB_PRIVATE==JOB_REPLY+CACHE_LINE,"private cache line");
_Static_assert(JOB_PRIVATE+sizeof(WorkerPrivate)<=AP_ENTRY64,"worker code overlap");
#endif
