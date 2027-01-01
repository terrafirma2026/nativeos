// One bounded response. No redirects, encodings or host supplied paths.
#pragma once
#include "fields.h"
#include <string.h>
static unsigned web_headers(const WebBody *b){
    const uint8_t *p=b->raw;
    unsigned i=0,end=b->size,length=0;
    if(end<19||memcmp(p,"HTTP/1.1 200 ",13))return 0;
    while(i+2<end){
        unsigned start=i;
        while(i+1<end&&p[i]!='\r'){
            if(p[i]<32||p[i]>126)return 0;
            i++;
        }
        if(i+1>=end||p[i+1]!='\n')return 0;
        if(start){
            unsigned sep=start;
            while(sep<i&&p[sep]!=':'){if(p[sep]==' ')return 0;sep++;}
            if(sep==start||sep==i)return 0;
            unsigned value=sep+1;
            while(value<i&&p[value]==' ')value++;
            if(!web_field(&length,p+start,sep-start,p+value,i-value))return 0;
        }
        i+=2;
    }
    return i+2==end?length:0;
}
static int web_bytes(WebBody *b,const uint8_t *p,unsigned n){
    if(!n)return -1;
    while(!b->length){
        if(b->size>=HEADER_LIMIT)return -1;
        if(!n)return 0;
        b->raw[b->size++]=*p++;
        n--;
        if(p[-1]!='\n'||b->size<4||memcmp(b->raw+b->size-4,"\r\n\r\n",4))continue;
        b->length=web_headers(b);
        if(!b->length)return -1;
        b->size=0;
    }
    if(b->length>STORE_LIMIT||b->size>b->length||n>b->length-b->size)return -1;
    memcpy(b->raw+b->size,p,n);
    b->size+=n;
    return b->size==b->length;
}
