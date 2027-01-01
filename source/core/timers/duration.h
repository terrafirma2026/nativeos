#pragma once
#include "units.h"
static inline UINT64 ticks_ns(UINT64 n){return ticks_for(hz,n,1000000000);}
static inline UINT64 ticks_us(UINT64 n){return ticks_for(hz,n,1000000);}
static inline UINT64 ticks_ms(UINT64 n){return ticks_for(hz,n,1000);}
static inline UINT64 ticks_seconds(UINT64 n){return ticks_for(hz,n,1);}
