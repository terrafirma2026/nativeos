#ifndef NATIVE_REPORT_FORMAT_H
#define NATIVE_REPORT_FORMAT_H
#include <stdint.h>
typedef struct Report {unsigned char *dst;unsigned n,cap;} Report;
// Share these loops across the diagnostic reports, even at -O3.
static __attribute__((noinline)) void say(Report *r,const char *s){
    while(*s&&r->n<r->cap)r->dst[r->n++]=*s++;
}
static __attribute__((noinline,unused)) void rnumber(Report *r,uint64_t value,unsigned radix,unsigned width){
    char buf[24];unsigned i=sizeof buf;
    buf[--i]=0;
    do{buf[--i]="0123456789abcdef"[value%radix];value/=radix;}while(value||sizeof(buf)-1-i<width);
    say(r,buf+i);
}
#endif
#define DEC(n) rnumber(r,(n),10,1)
#define HEX(n,w) rnumber(r,(n),16,(w))
#define SAY(t) say(r,(t))
#define ENDL() SAY("\r\n")
