// WPA2-Personal and CCMP-128. The station owns keys and replay state.
// Both PC targets use the same constant-time AES implementation from BearSSL.
#include <bearssl.h>
#include <string.h>

static void clear(void *p,size_t n){
    volatile uint8_t *b=p;
    while(n--)*b++=0;
}
static int equal(const uint8_t *a,const uint8_t *b,size_t n){
    unsigned diff=0;
    while(n--)diff|=*a++^*b++;
    return diff==0;
}
static void prf(const br_hmac_key_context *key,const void *msg,size_t n,uint8_t *out){
    br_hmac_context h;
    br_hmac_init(&h,key,0);
    br_hmac_update(&h,msg,n);
    br_hmac_out(&h,out);
    clear(&h,sizeof h);
}
int wifi_pmk(const char *ssid,const char *pass,uint8_t *out){
    size_t n=0,k=0;
    memset(out,0,32);
    while(n<33&&ssid[n])n++;
    while(k<64&&pass[k]){
        if(pass[k]<32||pass[k]>126)return 0;
        k++;
    }
    if(!n||n>32||k<8||k>63)return 0;
    br_hmac_key_context key;
    br_hmac_key_init(&key,&br_sha1_vtable,pass,k);
    uint8_t salt[36]={0},u[20],block[20];
    memcpy(salt,ssid,n);
    // PBKDF2-HMAC-SHA1, two blocks truncated to 32 bytes.
    for(unsigned i=0;i<2;i++){
        salt[n+3]=i+1;
        prf(&key,salt,n+4,u);
        memcpy(block,u,sizeof u);
        for(unsigned j=1;j<4096;j++){
            prf(&key,u,sizeof u,u);
            for(unsigned p=0;p<sizeof u;p++)block[p]^=u[p];
        }
        memcpy(out+i*20,block,i?12:20);
    }
    clear(u,sizeof u);
    clear(block,sizeof block);
    clear(&key,sizeof key);
    return 1;
}
static void pair(br_hmac_context *h,const uint8_t *a,const uint8_t *b,size_t n){
    int swap=memcmp(a,b,n)>0;
    br_hmac_update(h,swap?b:a,n);
    br_hmac_update(h,swap?a:b,n);
}
void wifi_ptk(const uint8_t *pmk,const uint8_t *sta,const uint8_t *ap,
              const uint8_t *snonce,const uint8_t *anonce,uint8_t *out){
    static const char label[]="Pairwise key expansion";
    br_hmac_key_context key;
    br_hmac_context base,h;
    br_hmac_key_init(&key,&br_sha1_vtable,pmk,32);
    br_hmac_init(&base,&key,0);
    br_hmac_update(&base,label,sizeof label);
    pair(&base,sta,ap,6);
    pair(&base,snonce,anonce,32);
    uint8_t block[20];
    for(uint8_t i=0;i<3;i++){
        h=base;
        br_hmac_update(&h,&i,1);
        br_hmac_out(&h,block);
        memcpy(out+20*i,block,i==2?8:20);
    }
    clear(block,sizeof block);
    clear(&h,sizeof h);
    clear(&base,sizeof base);
    clear(&key,sizeof key);
}
int wifi_mic(const uint8_t *kck,uint8_t *frame,size_t n,int verify){
    if(n<99||n>1536)return 0;
    uint8_t tag[16]={0};
    br_hmac_key_context key;
    br_hmac_context h;
    br_hmac_key_init(&key,&br_sha1_vtable,kck,16);
    br_hmac_init(&h,&key,sizeof tag);
    br_hmac_update(&h,frame,81);
    br_hmac_update(&h,tag,sizeof tag);
    br_hmac_update(&h,frame+97,n-97);
    br_hmac_out(&h,tag);
    int ok=!verify||equal(tag,frame+81,sizeof tag);
    if(!verify)memcpy(frame+81,tag,sizeof tag);
    clear(tag,sizeof tag);
    clear(&h,sizeof h);
    clear(&key,sizeof key);
    return ok;
}
// RFC 3394. With a zero IV and one block, CBC decrypts a single AES block.
int wifi_unwrap(const uint8_t *kek,const uint8_t *src,size_t n,uint8_t *dst){
    if(n<24||n>512||n%8)return 0;
    br_aes_ct_cbcdec_keys key;
    br_aes_ct_cbcdec_init(&key,kek,16);
    uint8_t b[16],iv[16];
    memcpy(b,src,8);
    memcpy(dst,src+8,n-8);
    unsigned count=n/8-1;
    for(unsigned t=count*6;t;t--){
        uint8_t *p=dst+8*((t-1)%count);
        b[6]^=t>>8;b[7]^=t;
        memcpy(b+8,p,8);
        memset(iv,0,sizeof iv);
        br_aes_ct_cbcdec_run(&key,iv,b,sizeof b);
        memcpy(p,b+8,8);
    }
    memset(iv,0xa6,8);
    int ok=equal(b,iv,8);
    if(!ok)clear(dst,n-8);
    clear(b,sizeof b);
    clear(iv,sizeof iv);
    clear(&key,sizeof key);
    return ok;
}
int wifi_ccmp(const uint8_t *tk,const uint8_t *nonce,const uint8_t *aad,size_t alen,
              uint8_t *data,size_t n,int rx){
    if((alen!=22&&alen!=24)||n>1512)return 0;
    br_aes_ct_ctrcbc_keys key;
    br_ccm_context c;
    br_aes_ct_ctrcbc_init(&key,tk,16);
    br_ccm_init(&c,&key.vtable);
    int ok=br_ccm_reset(&c,nonce,13,alen,n,8);
    if(ok){
        br_ccm_aad_inject(&c,aad,alen);
        br_ccm_flip(&c);
        br_ccm_run(&c,!rx,data,n);
        if(rx)ok=br_ccm_check_tag(&c,data+n);
        else ok=br_ccm_get_tag(&c,data+n)==8;
    }
    if(!ok)clear(data,n);
    clear(&c,sizeof c);
    clear(&key,sizeof key);
    return ok;
}
