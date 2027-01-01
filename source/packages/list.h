// Signed NCATv3 always has four rows. The optional system component is
// distributed with Native itself and never extends the signed wire format.
#ifndef NATIVE_PACKAGE_LIST_H
#define NATIVE_PACKAGE_LIST_H
#include "source.h"
enum { STORE_AUDIO=2, STORE_FILTER=3, STORE_COUNT=4, STORE_TINYCC=STORE_COUNT,
#ifdef NATIVE_TINYCC
       STORE_ROWS=STORE_COUNT+1
#else
       STORE_ROWS=STORE_COUNT
#endif
};
#include <stdint.h>
#include <stddef.h>
#define STORE_DIR "/workspace/.native-apps"
enum { STORE_OBJECT=4096, STORE_SOURCE=2048 };
typedef struct {
    char id[16]; // Zero-padded wire ID, also used for exact command matching.
    const char *title,*dir,*file;
    uint8_t *data;
    unsigned cap,services,dependencies;
} StoreItem;
// Keep protocol order, storage limits, paths and menu labels together.
// Reserve separate installed and available copies for variable data.
// Code is already pinned in the image and needs neither copy.
#define PACKAGE(id,title,file,size,services,deps) \
    {id,title,STORE_DIR "/" id,"/" file,(uint8_t[2*((size)+1)]){0},size,services,deps}
static const StoreItem store_items[]={
    {"elapsed","Elapsed",STORE_DIR "/elapsed","/elapsed.o",NULL,STORE_OBJECT,3,0},
    PACKAGE("counter","Counter","counter.c",STORE_SOURCE,0,0),
    PACKAGE("alc255","Dell ALC255 audio profile","preview.dat",32,0,0),
    PACKAGE("hdafilter","HDA preview filter","preview.haf",64,4,1u<<STORE_AUDIO),
    // Recognize the component on every build. Only STORE_ROWS are usable.
    {.id="tinycc",.title="TinyCC"},
};
#undef PACKAGE
_Static_assert(sizeof store_items/sizeof *store_items==STORE_TINYCC+1,"Store registry");

// Console and SSH both pass the part after "store". Consume the whole
// byte span, including for SSH requests without a trailing NUL.
static inline int store_space(char c){return c==' '||c=='\t'||c=='\r'||c=='\n'||c=='\f';}
static inline int store_parse(const char *s,size_t n,uint8_t *index){
    *index=0;
    while(n&&store_space(*s)){s++;n--;}
    while(n&&store_space(s[n-1]))n--;
    if(!n||(n==4&&!__builtin_memcmp(s,"list",4)))return 0;
    if(n==7&&!__builtin_memcmp(s,"refresh",7))return 3;
    size_t k=0;
    while(k<n&&!store_space(s[k]))k++;
    int op;
    if((k==7&&!__builtin_memcmp(s,"install",7))||(k==6&&!__builtin_memcmp(s,"update",6)))op=1;
    else if(k==6&&!__builtin_memcmp(s,"remove",6))op=2;
    else return -1;
    while(k<n&&store_space(s[k]))k++;
    for(unsigned i=0;i<=STORE_TINYCC;i++){
        const char *id=store_items[i].id;
        if(n-k==__builtin_strlen(id)&&!__builtin_memcmp(s+k,id,n-k)){*index=i;return op;}
    }
    return -1;
}
#endif
