// Convert once, at the call site. All deadlines use invariant TSC ticks.
// The boot calibration bounds the rate. Units range from seconds to ns.
#ifndef NATIVE_TIMER_UNITS_H
#define NATIVE_TIMER_UNITS_H
#include <stdint.h>
#define TSC_MAX_HZ UINT64_C(20000000000)
// Both clock rates are fixed after calibration. Cache the divisor once.
// The multiply-high estimate is exact or one low for any 64-bit input.
typedef struct {
    uint64_t divisor;
#ifdef __SIZEOF_INT128__
    uint64_t inverse;
#endif
} ClockScale;
static inline ClockScale clock_scale(uint64_t divisor){
    ClockScale s={.divisor=divisor};
#ifdef __SIZEOF_INT128__
    s.inverse=UINT64_MAX/divisor;
#endif
    return s;
}
static inline uint64_t clock_units(ClockScale s,uint64_t ticks){
#ifdef __SIZEOF_INT128__
    uint64_t q=(uint64_t)(((__uint128_t)ticks*s.inverse)>>64);
    return q+(ticks-q*s.divisor>=s.divisor);
#else
    return ticks/s.divisor;
#endif
}
// Intel SDM, CPUID.15H. Incomplete or implausible reports require calibration.
static inline uint64_t tsc_rate(uint32_t denominator,uint32_t numerator,uint32_t crystal){
    if(!denominator||!numerator||!crystal)return 0;
    uint64_t rate=((uint64_t)crystal*numerator+denominator/2)/denominator;
    return rate>=1000000&&rate<=TSC_MAX_HZ?rate:0;
}
static inline uint64_t ticks_for(uint64_t rate,uint64_t amount,uint32_t units){
    if(amount<=INT64_MAX/TSC_MAX_HZ)
        return (rate*amount+units-1)/units;
    // Rare long intervals. Avoid wrapping a large request into a short one.
#if !defined(__SIZEOF_INT128__) || defined(__aarch64__)
    // Divide first on targets without a linked 128-bit division runtime. Split the remainder to keep the product in 64 bits.
    uint64_t q=amount/units,r=amount%units;
    uint64_t tail=r*(rate/units)+(r*(rate%units)+units-1)/units;
    return rate&&q>(INT64_MAX-tail)/rate?UINT64_MAX:q*rate+tail;
#else
    __uint128_t n=(__uint128_t)rate*amount+units-1;
    if(n>=((__uint128_t)units<<63))return UINT64_MAX;
    return (uint64_t)(n/units);
#endif
}
static inline int tick_before(uint64_t a,uint64_t b){return (int64_t)(a-b)<0;}
#ifdef __SIZEOF_INT128__
// APIC initial count is 32 bits. Zero disarms, so round positive waits up.
// Split a long wait at the hardware limit and recheck the original deadline.
static inline uint32_t apic_count(uint64_t delay,uint64_t rate,uint32_t apic){
    __uint128_t n=(__uint128_t)delay*apic+rate-1;
    if(n>=((__uint128_t)rate<<32))return UINT32_MAX;
    return n<=UINT64_MAX?(uint64_t)n/rate:(uint32_t)(n/rate);
}
#endif
#endif
