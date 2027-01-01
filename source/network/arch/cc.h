#pragma once
#include <stdint.h>
uint32_t net_random(void);
#define LWIP_RAND() net_random()
#define LWIP_PLATFORM_DIAG(x) ((void)0)
#define LWIP_PLATFORM_ASSERT(x) __builtin_trap()
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_CTYPE_H 1
