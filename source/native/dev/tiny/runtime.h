// Minimal freestanding services for libtcc inside the simulated machine.
// All pointers and instruction addresses in this file belong to the guest.
#include "config.h"
static void message(long type,const char *text){
    register long id __asm__("a7")=type;
    register const char *p __asm__("a0")=text;
    __asm__ volatile("ecall"::"r"(id),"r"(p):"memory");
}
static void error(void *ctx,const char *s){message(0,s);}
static int print_line(const char *s){message(1,s);return 0;}
void abort(void){message(0,"Compiler stopped");__builtin_unreachable();}
void exit(int n){abort();}
void *memcpy(void *p,const void *s,size_t n){
    for(size_t i=0;i<n;i++)((char*)p)[i]=((const char*)s)[i];
    return p;
}
void *memset(void *p,int c,size_t n){while(n)((char*)p)[--n]=c;return p;}
void *memmove(void *p,const void *s,size_t n){
    if((uintptr_t)p<(uintptr_t)s)return memcpy(p,s,n);
    while(n){n--;((char*)p)[n]=((const char*)s)[n];}return p;
}
int memcmp(const void *a,const void *b,size_t n){
    const unsigned char *p=a,*q=b;
    while(n--){int d=*p++-*q++;if(d)return d;}return 0;
}
extern char heap_start[];
static size_t top=(size_t)heap_start;
void *malloc(size_t n){
    if(n>0x3C0000||top+n+32>0x3C0000)error(NULL,"TinyCC guest heap exhausted");
    size_t *p=(size_t*)top;
    top+=(n+31)&~15UL;
    p[1]=n;
    return p+2;
}
void *realloc(void *p,size_t n){
    void *q=malloc(n);
    if(p){size_t old=((size_t*)p)[-1];memcpy(q,p,n<old?n:old);}
    return q;
}
void free(void *p){} // Reclaim the entire guest after each run.
size_t strlen(const char *p){size_t n=0;while(p[n])n++;return n;}
char *strchr(const char *p,int c){while(*p&&*p!=c)p++;return *p==c?(char*)p:NULL;}
char *strrchr(const char *p,int c){
    char *q=NULL;do{if(*p==c)q=(char*)p;}while(*p++);return q;
}
char *strcpy(char *p,const char *s){return memcpy(p,s,strlen(s)+1);}
int strncmp(const char *a,const char *b,size_t n){
    while(n&&*a&&*a==*b){a++;b++;n--;}return n?(unsigned char)*a-(unsigned char)*b:0;
}
int strcmp(const char *a,const char *b){return strncmp(a,b,SIZE_MAX);}
unsigned long strtoul(const char *s,char **end,int base){
    unsigned long n=0;
    if(!base)base=*s=='0'?8:10;
    if(*s=='0'&&(s[1]=='x'||s[1]=='X')){base=16;s+=2;}
    for(;;){
        int c=*s,d=c>='0'&&c<='9'?c-'0':(c|32)>='a'&&(c|32)<='f'?(c|32)-'a'+10:99;
        if(d>=base)break;
        n=n*base+d;s++;
    }
    if(end)*end=(char*)s;
    return n;
}
long strtol(const char *s,char **end,int base){
    return *s=='-'?0UL-strtoul(s+1,end,base):strtoul(s,end,base);
}
unsigned long long strtoull(const char *s,char **e,int b){return strtoul(s,e,b);}
long long strtoll(const char *s,char **e,int b){return strtol(s,e,b);}
int atoi(const char *s){return strtol(s,NULL,10);}
int sscanf(const char *s,const char *fmt,...){
    if(strcmp(fmt,"%d.%d.%d"))abort();
    va_list args;va_start(args,fmt);
    for(int i=0;i<3;i++){*va_arg(args,int*)=atoi(s);if(i<2)s=strchr(s,'.')+1;}
    va_end(args);return 3;
}
int vsnprintf(char *p,size_t cap,const char *fmt,va_list ap){
    size_t n=0;
#define EMIT(c) do{char ch=(c);if(n+1<cap)p[n]=ch;n++;}while(0)
    while(*fmt){
        if(*fmt!='%'){EMIT(*fmt++);continue;}
        fmt++;
        while(*fmt>='0'&&*fmt<='9')fmt++;
        int limit=INT_MAX;
        if(fmt[0]=='.'&&fmt[1]=='*'){limit=va_arg(ap,int);fmt+=2;}
        int wide=0;while(*fmt=='l'||*fmt=='z'){wide=1;fmt++;}
        int k=*fmt;if(!k)break;fmt++;
        if(k=='s'){const char *q=va_arg(ap,const char*);if(q)while(limit-->0&&*q)EMIT(*q++);}
        else if(k=='c'){EMIT(va_arg(ap,int));}
        else if(k=='%'){EMIT('%');}
        else if(k=='d'||k=='u'||k=='x'||k=='i'){
            unsigned long v=wide?va_arg(ap,unsigned long):va_arg(ap,unsigned);
            if(k=='d'||k=='i'){
                if(!wide)v=(int)v;
                if((long)v<0){EMIT('-');v=0-v;}
            }
            unsigned base=k=='x'?16:10;
            char digits[24];int i=0;
            do{digits[i++]="0123456789abcdef"[v%base];v/=base;}while(v);
            while(i)EMIT(digits[--i]);
        }else abort();
    }
    if(cap)p[n<cap?n:cap-1]=0;
    return n;
#undef EMIT
}
int snprintf(char *p,size_t n,const char *fmt,...){
    va_list ap;va_start(ap,fmt);int r=vsnprintf(p,n,fmt,ap);va_end(ap);return r;
}
int sprintf(char *p,const char *fmt,...){
    va_list ap;va_start(ap,fmt);int r=vsnprintf(p,SIZE_MAX,fmt,ap);va_end(ap);return r;
}
void qsort(void *buf,size_t n,size_t size,int(*cmp)(const void*,const void*)){
    char *p=buf;
    for(size_t i=1;i<n;i++)for(size_t j=i;j&&cmp(p+j*size,p+(j-1)*size)<0;j--)
        for(size_t k=(j-1)*size;k<j*size;k++){char t=p[k];p[k]=p[k+size];p[k+size]=t;}
}
int printf(const char *s,...){return 0;}
int fflush(FILE *f){return 0;}
int fprintf(FILE *f,const char *s,...){return 0;}
int fputs(const char *s,FILE *f){return 0;}
int mprotect(void *p,size_t n,int prot){return 0;}
char *getcwd(char *s,size_t n){return NULL;}
int close(int fd){return 0;}
int lseek(int fd,long n,int whence){return -1;}
static const char *header;
int open(const char *path,int mode,...){
    if(path[0]=='.'&&path[1]=='/')path+=2;
    if(!strcmp(path,"stdio.h"))header="int puts(const char *);\n";
#ifdef TCC_TARGET_X86_64
    else if(!strcmp(path,"native.h"))header=
#include "native.inc"
        ;
    else if(!strcmp(path,"network.h"))header=
#include "network.inc"
        ;
    else if(!strcmp(path,"driver.h"))header=
#include "driver.inc"
        ;
    else if(!strcmp(path,"string.h"))header=
        "typedef unsigned long size_t;\n"
        "void *memcpy(void *,const void *,size_t);\n"
        "void *memmove(void *,const void *,size_t);\n"
        "void *memset(void *,int,size_t);\n"
        "size_t strlen(const char *);\n";
    else if(!strcmp(path,"stdint.h"))header=
        "typedef signed char int8_t;typedef unsigned char uint8_t;\n"
        "typedef short int16_t;typedef unsigned short uint16_t;\n"
        "typedef int int32_t;typedef unsigned uint32_t;\n"
        "typedef long int64_t,intptr_t;typedef unsigned long uint64_t,uintptr_t;\n";
#endif
    else return -1;
    return 4;
}
int read(int fd,void *out,size_t size){
    if(fd!=4||!header)return -1;
    size_t n=strlen(header);if(n>size)n=size;
    memcpy(out,header,n);header+=n;return n;
}
time_t time(time_t *p){abort();}
struct tm *localtime(time_t *p){abort();}
