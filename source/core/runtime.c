#include <stddef.h>
#if defined(__i386__) || defined(NATIVE_PORTABLE)
void *memset(void *dest,int ch,size_t n){
    unsigned char *p=dest;
    while(n--)*p++=ch;
    return dest;
}
#endif
#if defined(__i386__) || defined(__aarch64__)
void *memcpy(void *dest,const void *src,size_t n){
    unsigned char *d=dest;const unsigned char *s=src;
    while(n--)*d++=*s++;
    return dest;
}
void *memmove(void *dest,const void *src,size_t n){
    unsigned char *d=dest;const unsigned char *s=src;
    if((size_t)d<=(size_t)s)return memcpy(dest,src,n);
    while(n){--n;d[n]=s[n];}
    return dest;
}
#else
#include "memory/copy.h"
#include "cpu/simd.h"
// Linked library callers run on the BSP. Workers use their own local dispatch.
static unsigned wide_copy;
void copy_select(unsigned features){wide_copy=features&SIMD_AVX;}
void *copy_sse2(void *d,const void *s,size_t n){return copy_forward(d,s,n);}
// Libefi also provides memcpy alongside its initialization routines.
// Redirect linked callers without replacing any firmware services.
void *__wrap_memcpy(void *dst,const void *src,size_t n){
    if(wide_copy&&n>=128)return copy_avx(dst,src,n);
    return copy_forward(dst,src,n);
}
void *memmove(void *dst,const void *src,size_t n){
    return copy_move(dst,src,n);
}
#endif
int bcmp(const void *x,const void *y,size_t n){
    const unsigned char *a=x,*b=y;
    unsigned diff=0;
    for(size_t i=0;i<n;i++)diff|=a[i]^b[i];
    return (int)diff;
}
int memcmp(const void *x,const void *y,size_t n){
    const unsigned char *a=x,*b=y;
    for(size_t i=0;i<n;i++)if(a[i]!=b[i])return a[i]-b[i];
    return 0;
}
size_t strlen(const char *s){
    const char *p=s;
    while(*p)p++;
    return (size_t)(p-s);
}
char *strchr(const char *s,int ch){
    do{if(*s==(char)ch)return (char *)s;}while(*s++);
    return NULL;
}

int strcmp(const char *a,const char *b){
    while(*a && *a==*b){a++;b++;}
    return (unsigned char)*a-(unsigned char)*b;
}
char *strcpy(char *d,const char *s){
    char *out=d;while((*d++=*s++)){}return out;
}
