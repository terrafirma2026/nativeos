// U8 x S8 with exact INT32 output. The saturating pair step must be
// lossless before VPMADDWD sums adjacent words. Check K pairs per column.
#pragma once
#include "int8_avx2.h"
static inline int u8_safe(int x,int y,unsigned maximum){
    int positive=(x>0?x:0)+(y>0?y:0);
    int negative=(x<0?-x:0)+(y<0?-y:0);
    return maximum*positive<=32767 && maximum*negative<=32768;
}
static int u8_weights(const I8Matrix *m){
    for(unsigned k=0;k<I8_K;k+=2)
        for(unsigned j=0;j<I8_N;j++)
            if(!u8_safe(m->b[k][j],m->b[k+1][j],255))return 0;
    return 1;
}
#pragma GCC push_options
#pragma GCC target("avx2")
// Repeat the same 16 input pairs as the signed register benchmark.
// Eight independent accumulators. The result includes the unsigned offset.
#define U8_GROUP(a,b,c,d) \
    ".irp t,8,9,10,11\n\t" \
    "vpmaddubsw %[w],%[x],%%ymm\\t\n\t.endr\n\t" \
    ".irp t,8,9,10,11\n\t" \
    "vpmaddwd %[one],%%ymm\\t,%%ymm\\t\n\t.endr\n\t" \
    "vpaddd %%ymm8,%%ymm" #a ",%%ymm" #a "\n\t" \
    "vpaddd %%ymm9,%%ymm" #b ",%%ymm" #b "\n\t" \
    "vpaddd %%ymm10,%%ymm" #c ",%%ymm" #c "\n\t" \
    "vpaddd %%ymm11,%%ymm" #d ",%%ymm" #d "\n\t"
enum { U8_REG_MACS=64*64*32 };
static __attribute__((noinline)) int32_t u8_reg(const uint8_t *p,const int8_t *w){
    __m256i acc;
    unsigned turns=64;
    __asm__ volatile(
        ".irp a,0,1,2,3,4,5,6,7\n\t"
        "vpxor %%ymm\\a,%%ymm\\a,%%ymm\\a\n\t.endr\n\t"
        ".p2align 5\n1:\n\t.rept 8\n\t"
        U8_GROUP(0,1,2,3) U8_GROUP(4,5,6,7)
        ".endr\n\tdec %[n]\n\tjnz 1b\n\t"
        "vpaddd %%ymm4,%%ymm0,%%ymm0\n\tvpaddd %%ymm5,%%ymm1,%%ymm1\n\t"
        "vpaddd %%ymm6,%%ymm2,%%ymm2\n\tvpaddd %%ymm7,%%ymm3,%%ymm3\n\t"
        "vpaddd %%ymm2,%%ymm0,%%ymm0\n\tvpaddd %%ymm3,%%ymm1,%%ymm1\n\t"
        "vpaddd %%ymm1,%%ymm0,%[sum]"
        : [sum]"=x"(acc),[n]"+r"(turns)
        : [x]"x"(_mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i *)p))),
          [w]"x"(_mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i *)w))),
          [one]"x"(_mm256_set1_epi16(1))
        : "cc","ymm0","ymm1","ymm2","ymm3","ymm4","ymm5","ymm6","ymm7",
          "ymm8","ymm9","ymm10","ymm11");
    return i8_reduce(acc);
}
#undef U8_GROUP
static inline __m256i u8_four(__m256i a,__m256i b){
    return _mm256_madd_epi16(_mm256_maddubs_epi16(a,b),_mm256_set1_epi16(1));
}
static inline __m256i u8_join(__m128i l,__m128i h){
    return _mm256_inserti128_si256(_mm256_castsi128_si256(l),h,1);
}
// Four K values per column. Fold -128 * column sum into the initial C
// accumulators. Unsigned activations already arrive in row-major order.
static __attribute__((noinline)) void u8_pack(I8Pair *m){
    __m256i ones=_mm256_set1_epi8(1),z=_mm256_setzero_si256();
    __m256i *out=(__m256i *)m->y;
    for(unsigned j=0;j<I8_N;j+=16){
        __m256i l=z,h=z;
        for(unsigned k=0;k<I8_K;k+=4){
            __m128i a=_mm_load_si128((const __m128i *)&m->s.b[k][j]);
            __m128i b=_mm_load_si128((const __m128i *)&m->s.b[k+1][j]);
            __m128i c=_mm_load_si128((const __m128i *)&m->s.b[k+2][j]);
            __m128i d=_mm_load_si128((const __m128i *)&m->s.b[k+3][j]);
            __m128i ab=_mm_unpacklo_epi8(a,b),cd=_mm_unpacklo_epi8(c,d);
            __m256i x=u8_join(_mm_unpacklo_epi16(ab,cd),_mm_unpackhi_epi16(ab,cd));
            ab=_mm_unpackhi_epi8(a,b);cd=_mm_unpackhi_epi8(c,d);
            __m256i y=u8_join(_mm_unpacklo_epi16(ab,cd),_mm_unpackhi_epi16(ab,cd));
            _mm256_store_si256(out++,x);_mm256_store_si256(out++,y);
            l=_mm256_add_epi32(l,u8_four(ones,x));
            h=_mm256_add_epi32(h,u8_four(ones,y));
        }
        _mm256_store_si256((__m256i *)&m->bias[j],_mm256_slli_epi32(_mm256_sub_epi32(z,l),7));
        _mm256_store_si256((__m256i *)&m->bias[j+8],_mm256_slli_epi32(_mm256_sub_epi32(z,h),7));
    }
}
// Two weights, one broadcast, one temporary, one constant and ten sums
// fit in the sixteen architectural YMM registers.
#define U8_ROW(i) do { \
    __m256i v,t; \
    __asm__ volatile( \
        "vpbroadcastd %[group],%[v]\n\t" \
        "vpmaddubsw %[l],%[v],%[t]\n\t" \
        "vpmaddubsw %[h],%[v],%[v]\n\t" \
        "vpmaddwd %[one],%[t],%[t]\n\t" \
        "vpmaddwd %[one],%[v],%[v]\n\t" \
        "vpaddd %[t],%[x],%[x]\n\t" \
        "vpaddd %[v],%[y],%[y]" \
        : [v]"=&x"(v),[t]"=&x"(t),[x]"+x"(x##i),[y]"+x"(y##i) \
        : [l]"x"(l),[h]"x"(h),[one]"x"(one), \
          [group]"m"(*(const uint8_t (*)[4])&m->a[row+i][k])); \
} while(0)
#define U8_STORE(i) do { \
    _mm256_store_si256((__m256i *)&m->s.c[row+i][j],x##i); \
    _mm256_store_si256((__m256i *)&m->s.c[row+i][j+8],y##i); \
} while(0)
static inline __attribute__((always_inline)) void u8_rows(I8Pair *m,unsigned row,unsigned rows){
    const __m256i one=_mm256_set1_epi16(1);
    for(unsigned j=0;j<I8_N;j+=16){
        __m256i x0=_mm256_load_si256((const __m256i *)&m->bias[j]);
        __m256i y0=_mm256_load_si256((const __m256i *)&m->bias[j+8]);
        __m256i x1=x0,x2=x0,x3=x0,x4=x0,y1=y0,y2=y0,y3=y0,y4=y0;
        const int8_t *b=m->y+j*I8_K;
        #pragma GCC unroll 2
        for(unsigned k=0;k<I8_K;k+=4,b+=64){
            __m256i l=_mm256_load_si256((const __m256i *)b);
            __m256i h=_mm256_load_si256((const __m256i *)(b+32));
            U8_ROW(0);U8_ROW(1);U8_ROW(2);U8_ROW(3);
            if(rows==5)U8_ROW(4);
        }
        U8_STORE(0);U8_STORE(1);U8_STORE(2);U8_STORE(3);
        if(rows==5)U8_STORE(4);
    }
}
#undef U8_ROW
#undef U8_STORE
static __attribute__((noinline)) void u8_tile(I8Pair *m,unsigned row,unsigned rows){
    if(rows==4)u8_rows(m,row,4);
    else u8_rows(m,row,5);
}
#pragma GCC pop_options
static int u8_verify(I8Pair *m,unsigned row,unsigned rows){
    u8_tile(m,row,rows);
    for(unsigned i=row;i<row+rows;i++)
        for(unsigned j=0;j<I8_N;j++)
            if(m->s.c[i][j]!=i8_ref(m->s.a[i],(const int8_t *)m->s.b+j,I8_K,I8_N))return 1;
    return 0;
}
