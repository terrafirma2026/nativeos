// Native SSH v2 transport. Ported from the project's zssh protocol subset.
// See ../../network/vendor/zssh-LICENSE.txt. All cryptographic operations use libsodium.
#include "commands.h"
enum { MAX_PACKET=35000, CREDIT=32768, STACK_PAGES=48 };
typedef struct {Byte *p;unsigned n;} Bytes;
typedef struct {Byte key[64];uint32_t seq;} Cipher;
typedef struct Peer Peer;
struct Peer {
    Stream stream;
    uint64_t *sp,started,closing;
    int active,again,finished,graceful,role,power,pending,command;
    Command cmd;
    _Alignas(16) uint64_t stack[STACK_PAGES*512];
};
typedef struct {
    Peer peer[2];
    Byte host[64],pub[32],client[32],frame[128*1024];
    Peer *primary;
} Server;
static Server *server;
static Peer *current;
enum { PRIMARY=1,OBSERVER=2 };
static void pause_peer(int runnable){
    current->again=runnable;
    io_switch(&current->sp);
}
static void end_peer(void) __attribute__((noreturn));
static void end_peer(void){
    current->finished=1;
    pause_peer(0);
    lab_fault();
}
static void require(int ok){if(!ok)end_peer();}
static void submit(void (*run)(void *),void *arg){
    offload_start(&current->pending,run,arg);
    while(!offload_ready(&current->pending))pause_peer(0);
}
static void transfer_bytes(Byte *p,unsigned n,int sending){
    while(n){
        int count=sending?push(&current->stream,p,n):pull(&current->stream,p,n);
        require(count>=0);
        if(!count)pause_peer(0);
        else{p+=count;n-=count;}
    }
}
static uint32_t load32(const Byte *p){
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static void put32(Byte *p,uint32_t n){p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n;}
static Bytes take(Bytes *b,unsigned n){
    require(n<=b->n);
    Bytes part={b->p,n};
    b->p+=n;b->n-=n;
    return part;
}
static Byte byte(Bytes *b){return *take(b,1).p;}
static unsigned number(Bytes *b){return load32(take(b,4).p);}
static Bytes string(Bytes *b){unsigned n=number(b);return take(b,n);}
static int is(Bytes s,const char *text){return s.n==strlen(text)&&!memcmp(s.p,text,s.n);}
static void raw(Bytes *b,const void *src,unsigned n){memcpy(take(b,n).p,src,n);}
static void octet(Bytes *b,Byte n){*take(b,1).p=n;}
static void word(Bytes *b,unsigned n){put32(take(b,4).p,n);}
static void field(Bytes *b,const void *src,unsigned n){word(b,n);raw(b,src,n);}
static void text(Bytes *b,const char *s){field(b,s,strlen(s));}
typedef struct {
    Cipher rx,tx;
    Byte session[32],in[MAX_PACKET+20],out[MAX_PACKET+20];
    Byte client[256];
    unsigned client_len,secure,strict;
} SSH;
static Bytes begin(SSH *s,Byte type){
    Bytes p={s->out+5,MAX_PACKET-12};
    octet(&p,type);
    return p;
}
static void crypt_length(Cipher *c,Byte *p,Byte iv[8]){
    put32(iv,0);put32(iv+4,c->seq);
    require(!crypto_stream_chacha20_xor(p,p,4,iv,c->key+32));
}
static void seal(Cipher *c,Byte *p,unsigned n,const Byte iv[8],int tx){
    Byte mac[32];
    require(!crypto_stream_chacha20(mac,32,iv,c->key));
    if(!tx)require(!crypto_onetimeauth_poly1305_verify(p+n+4,p,n+4,mac));
    require(!crypto_stream_chacha20_xor_ic(p+4,p+4,n,iv,1,c->key));
    if(tx)require(!crypto_onetimeauth_poly1305(p+n+4,p,n+4,mac));
    sodium_memzero(mac,sizeof mac);
}
static void emit(SSH *s,Bytes p){
    unsigned n=p.p-s->out-4;
    unsigned pad=4+((8-((n+(s->secure?0:4)+4)&7))&7);
    s->out[4]=pad;
    random_bytes(p.p,pad);
    n+=pad;put32(s->out,n);
    if(s->secure){
        Byte iv[8];
        crypt_length(&s->tx,s->out,iv);
        seal(&s->tx,s->out,n,iv,1);
    }
    transfer_bytes(s->out,n+4+(s->secure?16:0),1);
    require(++s->tx.seq!=0);
}
static Bytes packet(SSH *s){
    Byte iv[8],length[4];
    transfer_bytes(s->in,4,0);
    memcpy(length,s->in,4);
    if(s->secure)crypt_length(&s->rx,length,iv);
    unsigned n=load32(length);
    require(n>=8&&n<=MAX_PACKET&&(n&7)==(s->secure?0u:4u));
    transfer_bytes(s->in+4,n+(s->secure?16:0),0);
    if(s->secure)seal(&s->rx,s->in,n,iv,0);
    require(++s->rx.seq!=0);
    unsigned pad=s->in[4];
    require(pad>=4&&pad+2<=n);
    return (Bytes){s->in+5,n-1-pad};
}
static int offered(Bytes list,const char *name){
    int index=1;
    while(list.n){
        unsigned n=0;
        while(n<list.n&&list.p[n]!=',')n++;
        if(is(take(&list,n),name))return index;
        if(list.n)byte(&list);
        index++;
    }
    return 0;
}
typedef crypto_hash_sha256_state Hash;
static void hash_field(Hash *h,const Byte *b,unsigned n){
    Byte len[4];put32(len,n);
    crypto_hash_sha256_update(h,len,4);
    crypto_hash_sha256_update(h,b,n);
}
static void derive(const Hash *base,Byte label,const Byte id[32],Byte out[64]){
    Hash h=*base;
    crypto_hash_sha256_update(&h,&label,1);
    crypto_hash_sha256_update(&h,id,32);
    crypto_hash_sha256_final(&h,out);
    h=*base;
    crypto_hash_sha256_update(&h,out,32);
    crypto_hash_sha256_final(&h,out+32);
}
static const char ident[]="SSH-2.0-NativeOS_" NATIVE_VERSION;
static const char host_alg[]="ssh-ed25519";
static const char cipher[]="chacha20-poly1305@openssh.com";
static void ed_blob(Bytes *p,const Byte *data,unsigned n){
    word(p,4+sizeof host_alg-1+4+n);
    text(p,host_alg);field(p,data,n);
}
// The session ID survives peer-initiated rekey. NEWKEYS itself uses the
// previous directions' keys, with sequence reset only in strict mode.
static void exchange(SSH *s,Bytes offer){
    Hash hash;
    crypto_hash_sha256_init(&hash);
    hash_field(&hash,s->client,s->client_len);
    hash_field(&hash,(const Byte *)ident,sizeof ident-1);
    hash_field(&hash,offer.p,offer.n);
    require(byte(&offer)==20);take(&offer,16);
    Bytes kex=string(&offer);
    if(!s->secure){
        s->strict=offered(kex,"kex-strict-c-v00@openssh.com")!=0;
        require(!s->strict||s->rx.seq==1);
    }
    int k=offered(kex,"curve25519-sha256"),host=offered(string(&offer),host_alg);
    require(k&&host);
    for(int i=0;i<2;i++)require(offered(string(&offer),cipher));
    string(&offer);string(&offer);
    for(int i=0;i<2;i++)require(offered(string(&offer),"none"));
    string(&offer);string(&offer);
    int discard=byte(&offer)&&(k!=1||host!=1);
    require(number(&offer)==0&&!offer.n);
    Bytes p=begin(s,20);
    random_bytes(take(&p,16).p,16);
    text(&p,"curve25519-sha256,kex-strict-s-v00@openssh.com");text(&p,host_alg);
    text(&p,cipher);text(&p,cipher);text(&p,"");text(&p,"");
    text(&p,"none");text(&p,"none");text(&p,"");text(&p,"");
    octet(&p,0);word(&p,0);
    hash_field(&hash,s->out+5,p.p-s->out-5);
    emit(s,p);
    if(discard)packet(s);
    Bytes init=packet(s);
    require(byte(&init)==30);
    Bytes client=string(&init);
    require(client.n==32&&!init.n);
    Byte private[32],pub[32],secret[33]={0},digest[32],sig[64];
    random_bytes(private,sizeof private);
    require(!crypto_scalarmult_curve25519_base(pub,private));
    require(!crypto_scalarmult_curve25519(secret+1,private,client.p));
    sodium_memzero(private,sizeof private);
    p=begin(s,31);
    Byte *start=p.p;
    ed_blob(&p,server->pub,32);
    crypto_hash_sha256_update(&hash,start,p.p-start);
    hash_field(&hash,client.p,32);hash_field(&hash,pub,32);
    unsigned i=1;
    while(i<33&&!secret[i])i++;
    require(i<33);
    if(secret[i]&128)i--;
    hash_field(&hash,secret+i,33-i);
    crypto_hash_sha256_final(&hash,digest);
    if(!s->secure)memcpy(s->session,digest,32);
    require(!crypto_sign_ed25519_detached(sig,NULL,digest,32,server->host));
    field(&p,pub,32);ed_blob(&p,sig,64);
    emit(s,p);
    crypto_hash_sha256_init(&hash);
    hash_field(&hash,secret+i,33-i);
    crypto_hash_sha256_update(&hash,digest,32);
    sodium_memzero(secret,sizeof secret);
    emit(s,begin(s,21));
    Bytes confirm=packet(s);
    require(byte(&confirm)==21&&!confirm.n);
    derive(&hash,'C',s->session,s->rx.key);
    derive(&hash,'D',s->session,s->tx.key);
    sodium_memzero(&hash,sizeof hash);
    if(s->strict)s->rx.seq=s->tx.seq=0;
    s->secure=1;
}
static Bytes message(SSH *s){
    for(;;){
        Bytes p=packet(s);
        switch(*p.p){
        case 1:end_peer();
        case 2:case 4:break;
        case 20:exchange(s,p);break;
        case 80:
            byte(&p);string(&p);
            if(byte(&p))emit(s,begin(s,82));
            break;
        default:return p;
        }
    }
}
static void authenticate(SSH *s){
    Byte banner[]= "SSH-2.0-NativeOS_" NATIVE_VERSION "\r\n";
    transfer_bytes(banner,sizeof banner-1,1);
    Byte c;
    do{
        transfer_bytes(&c,1,0);
        if(c=='\n')break;
        require(c&&s->client_len<255);
        s->client[s->client_len++]=c;
    }while(1);
    if(s->client_len&&s->client[s->client_len-1]=='\r')s->client_len--;
    require(s->client_len>=8&&!memcmp(s->client,"SSH-2.0-",8));
    exchange(s,packet(s));
    Bytes b=message(s);
    require(byte(&b)==5&&is(string(&b),"ssh-userauth")&&!b.n);
    Bytes reply=begin(s,6);text(&reply,"ssh-userauth");emit(s,reply);
    for(unsigned attempt=0;attempt<12;attempt++){
        b=message(s);
        Byte *request=b.p;
        require(byte(&b)==50);
        Bytes user=string(&b),service=string(&b),method=string(&b);
        if(is(method,"publickey")&&is(user,"lab")&&is(service,"ssh-connection")){
            int signed_request=byte(&b);
            Bytes alg=string(&b),key=string(&b);
            if(is(alg,host_alg)&&key.n==51&&is(string(&key),host_alg)){
                Bytes pk=string(&key);
                if(!key.n&&pk.n==32&&!sodium_memcmp(pk.p,server->client,32)){
                    if(!signed_request&&!b.n){
                        reply=begin(s,60);text(&reply,host_alg);ed_blob(&reply,pk.p,32);emit(s,reply);
                        continue;
                    }
                    unsigned n=b.p-request;
                    Bytes sig=string(&b);
                    require(!b.n&&is(string(&sig),host_alg));
                    Bytes value=string(&sig);
                    require(!sig.n&&value.n==64&&n<=MAX_PACKET-36);
                    put32(s->out,32);memcpy(s->out+4,s->session,32);
                    memcpy(s->out+36,request,n);
                    if(!crypto_sign_ed25519_verify_detached(value.p,s->out,n+36,server->client)){
                        emit(s,begin(s,52));
                        return;
                    }
                }
            }
        }
        reply=begin(s,51);text(&reply,"publickey");octet(&reply,0);emit(s,reply);
    }
    end_peer();
}
