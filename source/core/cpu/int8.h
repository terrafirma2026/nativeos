// Optional x64 diagnostic. Scratch is private to one worker and page aligned.
#pragma once
#include <stdint.h>
#include "page.h"
enum { I8_REG,I8_L1,I8_L2,I8_L3,I8_RAM,I8_TILE4,I8_TILE6,I8_FULL,I8_PHASES };
enum { I8_BATCH=8192,I8_BYTES=32<<20,I8_M=120,I8_N=96,I8_K=256,I8_SECONDS=60 };
enum { I8_RUN=1,I8_SOAK,I8_POST,I8_COMPARE,I8_S8_LONG,I8_U8_LONG };
enum { U8_REG=I8_PHASES,U8_TILE4,U8_TILE5,U8_FULL };
static const uint8_t i8_compare[]={I8_REG,U8_REG,I8_TILE6,U8_TILE4,U8_TILE5,I8_FULL,U8_FULL};
static inline unsigned i8_windows(unsigned mode){
    return mode==I8_RUN?I8_PHASES:mode==I8_COMPARE?sizeof i8_compare:I8_SECONDS;
}
typedef struct {
    int8_t a[I8_M][I8_K],b[I8_K][I8_N];
    int16_t x[I8_M*I8_K],y[I8_N*I8_K];
    int32_t c[I8_M][I8_N];
} I8Matrix;
typedef struct {
    I8Matrix s;
    _Alignas(64) uint8_t a[I8_M][I8_K];
    int8_t y[I8_N*I8_K];
    int32_t bias[I8_N];
} I8Pair;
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
