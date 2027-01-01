// One bounded, reclaimable heap per USB volume. All NTFS calls execute
// synchronously on the boot CPU. No malloc, TLS, OS or EFI boot services.
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <stdarg.h>
#include "../../core/host.h"
typedef struct Chunk { size_t size; struct Chunk *next; } Chunk;
enum { PAGES=2048 };
typedef struct {Chunk *base,*head;} Heap;
static Heap heaps[8],*heap;
int nt_heap(unsigned id){
    heap=heaps+id;
    if(!heap->base){
        heap->base=native_pages(PAGES);
        if(!heap->base)return 0;
        heap->head=heap->base;
        *heap->head=(Chunk){PAGES*4096-sizeof(Chunk),0};
    }
    return 1;
}
void nt_drop(unsigned id){
    if(heaps[id].base)native_release(heaps[id].base);
    heaps[id]=(Heap){0};
    heap=NULL;
}
static int err;
int *n_errno(void){return &err;}
void *n_malloc(size_t n){
    if(n>PAGES*4096)goto fail;
    n=((n?n:1)+15)&~(size_t)15;
    for(Chunk **p=&heap->head;*p;p=&(*p)->next){
        Chunk *c=*p;
        if(c->size<n)continue;
        if(c->size>=n+sizeof(Chunk)+16){
            Chunk *rest=(Chunk*)((char*)(c+1)+n);
            *rest=(Chunk){c->size-n-sizeof(*c),c->next};
            *p=rest;c->size=n;
        }else *p=c->next;
        return c+1;
    }
fail:
    err=ENOMEM;return NULL;
}
static void join(Chunk *c){
    Chunk *b=c->next;
    if(b&&(char*)(c+1)+c->size==(char*)b){
        c->size+=sizeof(*b)+b->size;c->next=b->next;
    }
}
void n_free(void *p){
    if(!p)return;
    Chunk *c=(Chunk*)p-1,*prev=0,**pos=&heap->head;
    while(*pos&&(uintptr_t)*pos<(uintptr_t)c){prev=*pos;pos=&prev->next;}
    c->next=*pos;*pos=c;join(c);if(prev)join(prev);
}
void *n_realloc(void *p,size_t n){
    if(!n){n_free(p);return NULL;}
    if(!p)return n_malloc(n);
    size_t old=((Chunk*)p)[-1].size;
    if(n<=old)return p;
    void *q=n_malloc(n);
    if(q){memcpy(q,p,old);n_free(p);}
    return q;
}
void *n_calloc(size_t n,size_t size){
    if(size&&n>SIZE_MAX/size){err=ENOMEM;return NULL;}
    void *p=n_malloc(n*size);if(p)memset(p,0,n*size);return p;
}
size_t n_strlen(const char *s){size_t n=0;while(s[n])n++;return n;}
char *n_strdup(const char *s){
    size_t n=n_strlen(s)+1;
    char *p=n_malloc(n);if(p)memcpy(p,s,n);return p;
}
int n_strncmp(const char *a,const char *b,size_t n){
    while(n--){int d=(unsigned char)*a-(unsigned char)*b++;if(d||!*a++)return d;}
    return 0;
}
int n_time(int unused,struct timespec *ts){
    (void)unused;ts->tv_sec=native_walltime();ts->tv_nsec=0;return 0;
}
int n_ffs(int x){return __builtin_ffs(x);}
unsigned n_major(uint64_t dev){return ((dev>>8)&4095)|((dev>>32)&0xfffff000);}
unsigned n_minor(uint64_t dev){return (dev&255)|((dev>>12)&0xffffff00);}
char *n_error(int code){(void)code;return "NTFS error";}
int ntfs_log_redirect(const char *fn,const char *file,int line,uint32_t level,
                      void *data,const char *format,...){
    (void)fn;(void)file;(void)line;(void)level;(void)data;(void)format;
#ifdef TRACE_NT
    extern void nt_trace(const char*,va_list);
    va_list ap;va_start(ap,format);nt_trace(format,ap);va_end(ap);
#endif
    return 0;
}
