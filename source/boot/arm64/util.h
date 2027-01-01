#include <stddef.h>
// Freestanding string operations required by libfdt.
void *memchr(const void *s,int ch,size_t n){
    const unsigned char *p=s;
    for(size_t i=0;i<n;i++)if(p[i]==(unsigned char)ch)return (void *)(p+i);
    return NULL;
}
size_t strnlen(const char *s,size_t n){
    size_t k=0;while(k<n&&s[k])k++;return k;
}
int strncmp(const char *a,const char *b,size_t n){
    for(size_t i=0;i<n;i++)if(!a[i]||a[i]!=b[i])return (unsigned char)a[i]-(unsigned char)b[i];
    return 0;
}
char *strrchr(const char *s,int c){
    const char *last=NULL;
    do{if(*s==(char)c)last=s;}while(*s++);
    return (char *)last;
}
