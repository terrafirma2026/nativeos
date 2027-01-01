// Optional x64 diagnostic. Scratch is private to one worker and page aligned.
#pragma once
#include <stdint.h>
#include "page.h"
enum { I8_REG,I8_L1,I8_L2,I8_L3,I8_RAM,I8_TILE4,I8_TILE6,I8_FULL,I8_PHASES };
enum { I8_BATCH=8192,I8_BYTES=32<<20,I8_M=120,I8_N=96,I8_K=256,I8_SECONDS=60 };
enum { I8_RUN=1,I8_SOAK,I8_POST };
typedef struct {
    int8_t a[I8_M][I8_K],b[I8_K][I8_N];
    int16_t x[I8_M*I8_K],y[I8_N*I8_K];
    int32_t c[I8_M][I8_N];
} I8Matrix;
typedef struct {
    uint64_t begin,end,cycles,macs;
    unsigned thermal;
} I8Sample;
typedef struct {
    _Alignas(64) int8_t *data;
    uint64_t start,hz,posted;
    unsigned mode,msr;
    _Alignas(64) uint64_t entered;
    unsigned phase,offset,seed,errors,signature,ready;
    I8Sample result[I8_SECONDS];
} I8Run;
_Static_assert(sizeof(I8Matrix)<=I8_BYTES,"INT8 scratch");
static inline I8Run *i8_run(uint8_t *page){return *(I8Run **)(page+AP_INT8);}
