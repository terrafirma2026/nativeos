// Explicit live test. Only the fixed catalogue endpoint is contacted.
// libslirp acts as an Ethernet gateway. DNS, TCP and TLS run in Native.
#include <slirp/libslirp.h>
#include <arpa/inet.h>
#define WEB_TUN
#define main tun_main
#define lab_send tun_send
#define lab_read tun_read
#define lab_wait tun_wait
#include "../../services/console/tun.c"
#undef main
#undef lab_send
#undef lab_read
#undef lab_wait
#include "network/https/client.h"
static Slirp *gw;
static unsigned asked,finished,fail,ntx,nrx,first,last;
static struct {uint8_t data[1536];unsigned len;} incoming[128];
typedef uint64_t UINT64;
static uint64_t ticks(void){return lab_time();}
static uint64_t hz=1000;
static int tick_before(uint64_t a,uint64_t b){return (int64_t)(a-b)<0;}
static uint8_t *tx_buffer(void){return tx;}
static int emit_frame(unsigned len){ntx++;slirp_input(gw,tx,len);return 1;}
#define send emit_frame
#include "network/web_route.h"
#undef send
static ssize_t queue(const void *p,size_t n,void *opaque){
    (void)opaque;
    assert(n<=1536&&last-first<128);
    unsigned i=last++%128;
    memcpy(incoming[i].data,p,n);incoming[i].len=n;
    return n;
}
static int64_t get_ns(void *opaque){(void)opaque;return ticks()*1000000;}
static void ignore_fd(int s,void *p){(void)s;(void)p;}
static void notify(void *p){(void)p;}
static void error_cb(const char *s,void *p){(void)p;fprintf(stderr,"%s\n",s);}
static struct pollfd fds[64];
static unsigned nfds;
static int add_fd(int s,int events,void *p){
    (void)p;
    assert(nfds<64);
    fds[nfds]=(struct pollfd){.fd=s,.events=
        (events&SLIRP_POLL_IN?POLLIN:0)|(events&SLIRP_POLL_OUT?POLLOUT:0)|
        (events&SLIRP_POLL_PRI?POLLPRI:0)};
    return nfds++;
}
static int events(int i,void *p){
    (void)p;
    unsigned e=fds[i].revents;
    return (e&POLLIN?SLIRP_POLL_IN:0)|(e&POLLOUT?SLIRP_POLL_OUT:0)|
           (e&POLLPRI?SLIRP_POLL_PRI:0)|(e&POLLERR?SLIRP_POLL_ERR:0)|(e&POLLHUP?SLIRP_POLL_HUP:0);
}
void lab_wait(uint64_t us){
    if(first<last||finished)return;
    uint32_t timeout=(us+999)/1000;
    nfds=0;
    slirp_pollfds_fill(gw,&timeout,add_fd,NULL);
    int r=poll(fds,nfds,timeout);
    slirp_pollfds_poll(gw,r<0,events,NULL);
}
unsigned lab_web_start(void){return asked++?0:wired.route.dns;}
void lab_web_finish(unsigned status){
    finished=1;fail=status;
    native_tls_clear();
    if(!status){
        assert(web_complete(&web_response));
        unsigned n=web_response.length;
        assert(fwrite(web_response.raw,1,n,stdout)==n);
    }
}
int lab_read(const uint8_t **p){
    if(finished)return -1;
    if(first==last)return 0;
    unsigned i=first++%128,n=incoming[i].len;
    memcpy(rx,incoming[i].data,n);nrx++;
    int size=web_input(rx,n);
    if(size){*p=rx+14;borrowed=1;return size;}
    if((n=respond(rx,n)))slirp_input(gw,rx,n);
    return 0;
}
int lab_send(size_t len){
    return web_output(tx,len)&&emit_frame(len+14);
}
int main(void){
    SlirpCb cb={.send_packet=queue,.guest_error=error_cb,.clock_get_ns=get_ns,.notify=notify,
        .register_poll_fd=ignore_fd,.unregister_poll_fd=ignore_fd};
    SlirpConfig cfg={.version=1,.in_enabled=1,.disable_host_loopback=1,
        .vhost={htonl(0x0a000202)},.vnetwork={htonl(0x0a000200)},.vnetmask={htonl(0xffffff00)},
        .vdhcp_start={htonl(0x0a00020f)},.vnameserver={htonl(0x0a000203)}};
    gw=slirp_new(&cfg,&cb,NULL);assert(gw);
    rx_check=RX_VERIFIED;
    unsigned char seed[32];assert(getrandom(seed,32,0)==32);
    wired.addr=0x0a00020f;mac[0]=2;mac[5]=15;
    wired.route=(LeaseRoute){0xffffff00,0x0a000202,0x0a000203};
    network_session(wired.addr,NULL,seed);
    slirp_cleanup(gw);
    fprintf(stderr,"Native client tx=%u rx=%u status=%u\n",ntx,nrx,fail);
    return !finished||fail;
}
