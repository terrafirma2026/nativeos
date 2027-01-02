#pragma once
// Two weights, one broadcast, one temporary, one constant and ten sums
// fit in the sixteen architectural YMM registers. Reserve the same two
// temporaries across rows so GCC keeps the live sums in place.
#define U8_ROW(i,ptr) do { \
    register __m256i v __asm__("ymm14"),t __asm__("ymm15"); \
    __asm__( \
        "vpbroadcastd %[group],%[v]\n\t" \
        "vpmaddubsw %[l],%[v],%[t]\n\t" \
        "vpmaddubsw %[h],%[v],%[v]\n\t" \
        "vpmaddwd %[one],%[t],%[t]\n\t" \
        "vpmaddwd %[one],%[v],%[v]\n\t" \
        "vpaddd %[t],%[x],%[x]\n\t" \
        "vpaddd %[v],%[y],%[y]" \
        : [v]"=&x"(v),[t]"=&x"(t),[x]"+x"(x##i),[y]"+x"(y##i) \
        : [l]"xm"(l),[h]"xm"(h),[one]"x"(one), \
          [group]"m"(*(const uint8_t (*)[4])(ptr))); \
} while(0)
