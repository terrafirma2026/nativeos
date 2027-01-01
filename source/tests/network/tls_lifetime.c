// Exercise the real client allocator and teardown without a network.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "network/https/client.h"
#include "core/host.h"

static int fail,live;
static unsigned bytes;
static const uint8_t seed[32]={1}; // Local test fixture. Never transmitted.
uint64_t native_walltime(void){return 1790000000;}
void *native_pages(unsigned pages){
    assert(!live&&pages);
    if(fail)return NULL;
    bytes=4096*pages;
    live=1;
    return calloc(1,bytes);
}
void native_release(void *p){
    assert(live&&p);
    for(unsigned i=0;i<bytes;i++)assert(!((uint8_t *)p)[i]);
    live=0;
    free(p);
}
int main(void){
    uint8_t *span;
    unsigned len;
    fail=1;
    assert(!native_tls_begin(seed)&&!live);
    native_tls_clear();
    fail=0;
    for(unsigned i=0;i<3;i++){
        assert(native_tls_begin(seed)&&live);
        assert(!native_tls_begin(seed));
        assert(native_tls_io(&span,&len)==TLS_SEND&&span&&len);
        native_tls_clear();
        native_tls_clear();
        assert(!live&&native_tls_io(&span,&len)<0);
    }
    printf("PASS HTTPS allocation failure, cancellation, release and reuse (%u bytes)\n",bytes);
}
