#pragma once
// Completion lanes on the boot CPU. A shared storage interrupt can
// complete either (or both) of the two independent NVMe groups.
#define WAKE_DISK 0
#define WAKE_PEER 1
#define WAKE_WIFI 2
#define WAKE_GPU 3
#define WAKE_WORKER 4
#define WAKE_CARD 5
#define WAKE_BOARD 6
#define WAKE_READER 7
#define WAKE_READERS 3
#define WAKE_COUNT (WAKE_READER+WAKE_READERS)
#define WAKE_REPLIES ((1<<WAKE_WORKER)|(((1<<WAKE_READERS)-1)<<WAKE_READER))
#define WAKE_STORAGE ((1<<WAKE_DISK)|(1<<WAKE_PEER))
#ifndef __ASSEMBLER__
#include <stdint.h>
extern volatile uint32_t io_notices;
// Only the local device interrupt class publishes. No nested writers.
static inline void io_post(uint32_t mask){io_notices|=mask;}
#endif
