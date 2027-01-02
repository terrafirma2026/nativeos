#include "host.h"
#include "lwip/udp.h"
#include "lwip/init.h"
#include "lwip/tcp.h"
#include "lwip/dns.h"
#include "lwip/timeouts.h"
#include "lwip/priv/tcp_priv.h"
#include <crypto_core_ed25519.h>
#include <crypto_stream_chacha20.h>
#include <utils.h>
#include <string.h>
uint64_t lab_time(void);
void lab_wait(uint64_t);
int lab_service(int);
void lab_transport(uint64_t (*)(void *),void *);
int lab_read(const uint8_t **);
void lab_release(void);
uint8_t *lab_tx(void);
int lab_send(size_t);
void lab_fault(void) __attribute__((noreturn));
typedef uint8_t Byte;
static Byte random_key[32];
static uint64_t nonce;
static void random_bytes(void *dst,size_t len){
    uint64_t n=++nonce;
    if(!n||crypto_stream_chacha20(dst,len,(const Byte *)&n,random_key))lab_fault();
}
uint32_t net_random(void){uint32_t n;random_bytes(&n,sizeof n);return n;}
uint32_t sys_now(void){return lab_time();}
void sodium_misuse(void){lab_fault();}

typedef struct {
    struct tcp_pcb *pcb;
    struct pbuf *input;
    unsigned offset;
    int eof;
    void (*notify)(void *,unsigned);
} Stream;
static struct netif nic;
static int initialized,link_down,received;
static uint64_t next_check;
static err_t output(struct netif *dev,struct pbuf *p,const ip4_addr_t *dst){
    (void)dev;(void)dst;
    if(p->tot_len>1500)return ERR_BUF;
    Byte *out=lab_tx();
    if(!out)return ERR_MEM;
    pbuf_copy_partial(p,out,p->tot_len,0);
    if(!lab_send(p->tot_len))return ERR_MEM;
    net_host.tx+=p->tot_len;
    return ERR_OK;
}
static err_t interface_up(struct netif *dev){
    dev->name[0]='n';dev->name[1]='o';
    dev->output=output;dev->mtu=1500;
    dev->flags=NETIF_FLAG_UP|NETIF_FLAG_LINK_UP|NETIF_FLAG_BROADCAST;
    return ERR_OK;
}
static err_t incoming(void *arg,struct tcp_pcb *pcb,struct pbuf *p,err_t err){
    Stream *s=arg;
    if(!p){
        s->eof=1;
        if(s->notify)s->notify(s,NET_END);
        return ERR_OK;
    }
    if(err!=ERR_OK)return err;
    if(!s->input)s->input=p;
    else{
        // Retain at most one ordinary RX packet per stream. A pipelined
        // reader can send many small requests while waiting for a reply.
        // Never pin the receive pool needed for ACK, FIN and RST behind it.
        struct pbuf *data=pbuf_clone(PBUF_RAW,PBUF_RAM,p);
        if(!data)return ERR_MEM; // lwIP owns and retries refused data.
        pbuf_free(p);
        pbuf_cat(s->input,data);
    }
    tcp_ack_now(pcb);
    if(s->notify)s->notify(s,NET_READ);
    return ERR_OK;
}
static void lost(void *arg,err_t err){
    (void)err;
    Stream *s=arg;
    s->pcb=NULL;s->eof=1;
    if(s->notify)s->notify(s,NET_ERROR);
}
static void attach(Stream *s,struct tcp_pcb *pcb){
    *s=(Stream){.pcb=pcb};
    tcp_arg(pcb,s);tcp_err(pcb,lost);tcp_recv(pcb,incoming);
    tcp_nagle_disable(pcb);
}
static void detach(Stream *s,int reset){
    if(s->input)pbuf_free(s->input);
    if(s->pcb){
        tcp_sent(s->pcb,NULL);tcp_arg(s->pcb,NULL);tcp_err(s->pcb,NULL);tcp_recv(s->pcb,NULL);
        if(reset||tcp_close(s->pcb)!=ERR_OK)tcp_abort(s->pcb);
    }
    *s=(Stream){0};
}
// Zero parks, a negative result terminates the transaction.
static int pull(Stream *s,Byte *dst,unsigned n){
    if(!s->input)return !s->pcb||s->eof?-1:0;
    struct pbuf *p=s->input;
    unsigned take=p->tot_len-s->offset;
    if(take>n)take=n;
    pbuf_copy_partial(p,dst,take,s->offset);
    s->offset+=take;
    while(p&&s->offset>=p->len){
        s->offset-=p->len;
        s->input=p->next;p->next=NULL;pbuf_free(p);p=s->input;
    }
    if(s->pcb)tcp_recved(s->pcb,take);
    return take;
}
static int push(Stream *s,const Byte *src,unsigned n){
    if(!s->pcb)return -1;
    if(n>tcp_sndbuf(s->pcb))n=tcp_sndbuf(s->pcb);
    if(!n)return 0;
    err_t e=tcp_write(s->pcb,src,n,TCP_WRITE_FLAG_COPY);
    if(e==ERR_MEM)return 0;
    if(e!=ERR_OK)return -1;
    tcp_output(s->pcb);
    return n;
}
static struct pbuf *packet_copy(const Byte *pkt,unsigned n){
    if(!pkt||!n||n>1500)return NULL;
    struct pbuf *p=pbuf_alloc(PBUF_RAW,n,PBUF_POOL);
    if(p)pbuf_take(p,pkt,n);
    return p;
}
static void deliver(struct pbuf *p){
    if(p){net_host.rx+=p->tot_len;ip4_input(p,&nic);}
}
static uint64_t timeout_us(int runnable){
    // A busy foreground must service timers but won't use a sleep estimate.
    if(runnable){sys_check_timeouts();return 0;}
    // The usual packet arrives before the next lwIP timer. A due handler
    // can change the list, so only that path needs another clock sample.
    uint64_t ms=sys_timeouts_sleeptime();
    if(!ms){
        sys_check_timeouts();
        ms=sys_timeouts_sleeptime();
    }else PBUF_CHECK_FREE_OOSEQ();
    if(ms>1000)ms=1000;
    if(next_check!=UINT64_MAX){
        uint64_t now=lab_time();
        if(next_check<=now)return 0;
        if(ms>next_check-now)ms=next_check-now;
    }
    return ms*1000;
}
// Only the IP layer runs on a borrowed stack. The RX descriptor returns
// before any application or filesystem callback can take ownership.
static void receive_packet(void){
    const Byte *pkt=NULL;
    int n=lab_read(&pkt);
    if(n<0){link_down=1;return;}
    if(n>0){
        struct pbuf *p=packet_copy(pkt,n);
        lab_release();
        deliver(p);
        received=1;
    }
}
static uint64_t progress(void *arg){
    (void)arg;
    receive_packet();
    return link_down?0:timeout_us(0);
}
#include "https/transfer.h"
static void deadline(uint64_t at){if(at<next_check)next_check=at;}
#include "../services/console/peers.h"
#include "endpoints.h"

static void service_loop(void){
    int closing=0;
    while(!link_down){
        // progress caps the wait at one second. Only clients set absolute deadlines.
        received=0;next_check=UINT64_MAX;
        lab_transport(progress,&nic);
        int resume=!closing&&ssh_step();
        int mode=lab_service(resume);
        if(mode==1&&resume)run_peer(server->primary);
        lab_transport(NULL,NULL);
        if(mode<0)continue;
        int wake=closing;
        closing=mode==2;
        if(!closing){
            wake|=ssh_sync();
            wake|=web_step();
        }
        receive_packet();
        if(link_down)break;
        uint64_t delay=timeout_us(received||wake);
        if(delay)lab_wait(delay);
    }
}
// Allocate the peer stacks only on a provisioned machine.
static __attribute__((noinline)) void with_ssh(const Byte *keys){
    Server state={0};
    ssh_start(&state,keys);
    service_loop();
    ssh_stop();
}
static int network_open(uint32_t ip,const Byte *seed,const Byte *keys){
    memcpy(random_key,seed,sizeof random_key);nonce=0;
    link_down=0;
    ip4_addr_t address={.addr=lwip_htonl(ip)},mask={.addr=net_host.mask?lwip_htonl(net_host.mask):UINT32_MAX};
    if(!initialized){
        lwip_init();
        if(!netif_add(&nic,&address,&mask,NULL,NULL,interface_up,ip4_input))lab_fault();
        netif_set_default(&nic);
        initialized=1;
    }else netif_set_addr(&nic,&address,&mask,NULL);
    endpoints_start();
    return keys&&crypto_core_ed25519_is_valid_point(keys+32);
}
static void network_close(void){
    endpoints_stop();
    while(tcp_active_pcbs)tcp_abort(tcp_active_pcbs);
    while(tcp_tw_pcbs)tcp_abort(tcp_tw_pcbs);
    sodium_memzero(random_key,sizeof random_key);
}

void network_run(uint32_t ip,const Byte *keys,const Byte *seed){
    if(network_open(ip,seed,keys))with_ssh(keys);
    else service_loop();
    detach(&web.stream,1);web.phase=IDLE;
    network_close();
}

#ifdef NATIVE_ARM64
// Event hosts with their own foreground loop supply completed frames and
// schedule a one-shot wake using the returned delay. Never run an app in RX.
void transport_open(uint32_t ip,const Byte *seed,const Byte *keys){
    if(network_open(ip,seed,keys)){
        static Server state;
        ssh_start(&state,keys);
    }
}
void transport_receive(const Byte *ip,unsigned n){deliver(packet_copy(ip,n));}
uint64_t transport_turn(void){
    next_check=UINT64_MAX;
    ssh_step();
    return timeout_us(ssh_sync());
}
void transport_close(void){
    if(server)ssh_stop();
    network_close();
}
#endif
