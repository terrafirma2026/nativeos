// x86-64 SSE2. Ordinary RAM only. Consume every byte of an overlapping
// block before overwriting any of it, and never read past the requested end.
#ifndef LAB_COPY_H
#define LAB_COPY_H
#include <stdint.h>
#include <stddef.h>
#include <immintrin.h>
static inline void copy_block(unsigned char *d,const unsigned char *s){
    __m128i x=_mm_loadu_si128((const __m128i *)s);
    _mm_storeu_si128((__m128i *)d,x);
}
// Load both ends before storing so this tail also works for memmove.
static inline void copy_tail(unsigned char *d,const unsigned char *s,size_t n){
    if(n>=8){
        uint64_t a,b;
        __builtin_memcpy(&a,s,8);__builtin_memcpy(&b,s+n-8,8);
        __builtin_memcpy(d,&a,8);__builtin_memcpy(d+n-8,&b,8);
    }else if(n>=4){
        uint32_t a,b;
        __builtin_memcpy(&a,s,4);__builtin_memcpy(&b,s+n-4,4);
        __builtin_memcpy(d,&a,4);__builtin_memcpy(d+n-4,&b,4);
    }else if(n){
        unsigned char a=s[0],b=s[n/2],c=s[n-1];
        d[0]=a;d[n/2]=b;d[n-1]=c;
    }
}
static inline void *copy_forward(void *dst,const void *src,size_t n){
    unsigned char *d=dst;
    const unsigned char *s=src;
    while(n>=64){
        copy_block(d,s);copy_block(d+16,s+16);
        copy_block(d+32,s+32);copy_block(d+48,s+48);
        d+=64;s+=64;n-=64;
    }
    while(n>=16){copy_block(d,s);d+=16;s+=16;n-=16;}
    if(n)copy_tail(d,s,n);
    return dst;
}
// A 256-bit load/store needs AVX. AVX2 integer arithmetic is tested
// separately by the FIR benchmark. Ordinary RAM, forward copies only.
static __attribute__((target("avx"),noinline,unused)) void *copy_avx(void *dst,const void *src,size_t n){
    unsigned char *d=dst;
    const unsigned char *s=src;
    if(n<128)return copy_forward(dst,src,n);
    // memcpy only. Cover the ends once up front so the aligned middle can
    // overlap them without reading outside either buffer or looping on bytes.
    unsigned char *end=d+n;
    __m256i last=_mm256_loadu_si256((const __m256i *)(s+n-32));
    unsigned skip=(-(uintptr_t)d)&31;
    if(skip){
        _mm256_storeu_si256((__m256i *)d,_mm256_loadu_si256((const __m256i *)s));
        d+=skip;s+=skip;n-=skip;
    }
    while(n>=128){
        __m256i a=_mm256_loadu_si256((const __m256i *)s);
        __m256i b=_mm256_loadu_si256((const __m256i *)(s+32));
        __m256i c=_mm256_loadu_si256((const __m256i *)(s+64));
        __m256i e=_mm256_loadu_si256((const __m256i *)(s+96));
        _mm256_store_si256((__m256i *)d,a);
        _mm256_store_si256((__m256i *)(d+32),b);
        _mm256_store_si256((__m256i *)(d+64),c);
        _mm256_store_si256((__m256i *)(d+96),e);
        d+=128;s+=128;n-=128;
    }
    while(n>32){
        _mm256_store_si256((__m256i *)d,_mm256_loadu_si256((const __m256i *)s));
        d+=32;s+=32;n-=32;
    }
    if(n)_mm256_storeu_si256((__m256i *)(end-32),last);
    return dst;
}
static inline void *copy_move(void *dst,const void *src,size_t n){
    unsigned char *d=dst;
    const unsigned char *s=src;
    if(d==s||!n)return dst;
    if((uintptr_t)d-(uintptr_t)s>=n)return copy_forward(d,s,n);
    while(n>=16){n-=16;copy_block(d+n,s+n);}
    while(n){--n;d[n]=s[n];}
    return dst;
}
#endif
