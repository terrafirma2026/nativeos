// The TCP stack borrows one BearSSL record span per event turn.
#include <bearssl.h>
#include "roots.h"
#include "../../core/host.h"
#include "../../packages/source.h"
#include "response.h"
static const br_x509_trust_anchor anchors[]={
    {{X1,sizeof X1},BR_X509_TA_CA,{BR_KEYTYPE_RSA,{.rsa={modulus,sizeof modulus,exponent,sizeof exponent}}}},
    {{X2,sizeof X2},BR_X509_TA_CA,{BR_KEYTYPE_EC,{.ec={BR_EC_secp384r1,point,sizeof point}}}}
};
static const char query[]="GET " NATIVE_STORE_PATH " HTTP/1.1\r\n"
    "Host: " NATIVE_STORE_HOST "\r\nConnection: close\r\nAccept-Encoding: identity\r\n\r\n";
WebBody web_response;
typedef struct {
    br_ssl_client_context client;
    br_x509_minimal_context verifier;
    unsigned char buffer[BR_SSL_BUFSIZE_BIDI];
    unsigned sent;
} TlsSession;
static TlsSession *tls;
void native_tls_clear(void){
    if(!tls)return;
    volatile uint8_t *p=(volatile uint8_t *)tls;
    for(unsigned i=0;i<sizeof *tls;i++)p[i]=0;
    native_release(tls);
    tls=NULL;
}
int native_tls_begin(const uint8_t *entropy){
    uint64_t utc=native_walltime();
    static const uint16_t suites[]={
        BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256, BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256
    };
    if(!entropy||utc<1704067200||utc>253402300799ULL)return 0;
    // The network executor owns this allocation only during a refresh.
    if(tls)return 0;
    tls=native_pages((sizeof *tls+4095)/4096);
    if(!tls)return 0;
    memset(tls,0,sizeof *tls);
    web_response.size=web_response.length=0;
    br_ssl_client_init_full(&tls->client,&tls->verifier,anchors,2);
    br_x509_minimal_set_time(&tls->verifier,719528+utc/86400,utc%86400);
    br_ssl_engine_context *e=&tls->client.eng;
    br_ssl_engine_set_versions(e,BR_TLS12,BR_TLS12);
    br_ssl_engine_set_suites(e,suites,sizeof suites/sizeof suites[0]);
    br_ssl_engine_set_buffer(e,tls->buffer,sizeof tls->buffer,1);
    br_ssl_engine_inject_entropy(e,entropy,32);
    if(br_ssl_client_reset(&tls->client,NATIVE_STORE_HOST,0))return 1;
    native_tls_clear();
    return 0;
}
int native_tls_io(uint8_t **ptr,unsigned *size){
    if(!tls)return -1;
    br_ssl_engine_context *e=&tls->client.eng;
    unsigned state=br_ssl_engine_current_state(e);
    size_t len=0;
    if(state&BR_SSL_CLOSED)return -1;
    if(state&BR_SSL_SENDREC){
        *ptr=br_ssl_engine_sendrec_buf(e,&len);
        *size=len;return TLS_SEND;
    }
    if((state&BR_SSL_SENDAPP)&&!tls->sent){
        unsigned char *p=br_ssl_engine_sendapp_buf(e,&len);
        if(!p||len<sizeof query-1)return -1;
        memcpy(p,query,sizeof query-1);
        br_ssl_engine_sendapp_ack(e,sizeof query-1);
        br_ssl_engine_flush(e,0);
        tls->sent=1;
        return TLS_AGAIN;
    }
    if(state&BR_SSL_RECVAPP){
        const unsigned char *p=br_ssl_engine_recvapp_buf(e,&len);
        int r=tls->sent?web_bytes(&web_response,p,len):-1;
        br_ssl_engine_recvapp_ack(e,len);
        return r<0?-1:r?0:TLS_AGAIN;
    }
    if(state&BR_SSL_RECVREC){
        *ptr=br_ssl_engine_recvrec_buf(e,&len);
        *size=len;return TLS_RECV;
    }
    return -1;
}
void native_tls_ack(int op,unsigned n){
    if(!tls)return;
    if(op==TLS_SEND)br_ssl_engine_sendrec_ack(&tls->client.eng,n);
    if(op==TLS_RECV)br_ssl_engine_recvrec_ack(&tls->client.eng,n);
}
