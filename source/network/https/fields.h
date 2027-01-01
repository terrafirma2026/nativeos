// Same bounded catalogue framing for UEFI fields and Native HTTP spans.
#pragma once
#include "client.h"
#include <stddef.h>
static int ascii_name(const uint8_t *p,size_t n,const char *name){
    for(size_t i=0;i<n;i++){
        unsigned c=p[i];
        if(c>='A'&&c<='Z')c+='a'-'A';
        if(!*name||c!=(unsigned char)*name++)return 0;
    }
    return !*name;
}
static int web_field(unsigned *length,const uint8_t *name,size_t n,const uint8_t *value,size_t bytes){
    if(ascii_name(name,n,"transfer-encoding")||ascii_name(name,n,"content-encoding"))return 0;
    if(!ascii_name(name,n,"content-length"))return 1;
    if(*length)return 0;
    unsigned size=0;
    for(size_t i=0;i<bytes;i++){
        if(value[i]<'0'||value[i]>'9')return 0;
        size=size*10+value[i]-'0';
        if(size>STORE_LIMIT)return 0;
    }
    if(size<=256)return 0;
    *length=size;
    return 1;
}
