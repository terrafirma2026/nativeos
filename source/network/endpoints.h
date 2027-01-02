// One NX64 window owns the endpoint set. Packet callbacks only set bits.
// Handles carry a generation so a late event cannot alias a reused slot.
enum { ENDPOINTS=NET_SLOTS, LISTENER=1, CLIENT, DATAGRAM };
typedef struct {
    Stream stream; // first: the stream callback also addresses its endpoint
    struct udp_pcb *udp;
    struct tcp_pcb *listener;
    NetAddress peer;
    unsigned hop,events,destination;
    int id,parent;
    unsigned char kind,connecting,retries;
} Endpoint;
static Endpoint endpoints[ENDPOINTS];
static unsigned used,ready,resolving,generation,cursor;
static unsigned bit(Endpoint *e){return 1u<<(e-endpoints);}
static Endpoint *lookup(int id){
    unsigned i=net_slot(id);
    return id>0&&i<ENDPOINTS&&endpoints[i].id==id?endpoints+i:NULL;
}
static void signal_event(void *arg,unsigned flags){
    Endpoint *e=arg;
    e->events|=flags;
    if(!e->parent){ready|=bit(e);net_host.pending=1;}
}
static int next_event(unsigned *flags){
    if(!ready||!flags)return 0;
    // Rotate after each delivery so a busy socket cannot starve another.
    unsigned mask=ready&(~0u<<cursor);
    unsigned i=__builtin_ctz(mask?mask:ready);
    cursor=i+1;
    Endpoint *e=endpoints+i;
    ready&=~bit(e);*flags=e->events;e->events=0;
    net_host.pending=!!ready;
    return e->id;
}
static Endpoint *reserve(unsigned kind){
    unsigned free_slots=~used&((1u<<ENDPOINTS)-1);
    if(!free_slots)return NULL;
    unsigned i=__builtin_ctz(free_slots);
    Endpoint *e=endpoints+i;
    if(++generation>0x3ffffff)generation=1;
    e->id=(int)(generation<<5|i);e->kind=kind;
    used|=bit(e);
    if(kind==DATAGRAM)net_host.udp++;
    else if(kind==LISTENER)net_host.listeners++;
    return e;
}
static void retry_route(void *arg);
static void retire(Endpoint *e,int reset){
    unsigned mask=bit(e);
    if(resolving&mask){sys_untimeout(retry_route,e);resolving&=~mask;}
    if(e->kind==LISTENER){
        if(e->listener)tcp_close(e->listener);
        for(unsigned m=used;m;m&=m-1){
            Endpoint *child=endpoints+__builtin_ctz(m);
            if(child->parent==e->id)retire(child,1);
        }
        net_host.listeners--;
    }else{
        if(e->udp)udp_remove(e->udp);
        detach(&e->stream,reset);
        if(e->kind==DATAGRAM)net_host.udp--;
    }
    *e=(Endpoint){0};used&=~mask;ready&=~mask;
    net_host.pending=!!ready;
}
static void net_close(int id){
    Endpoint *e=lookup(id);
    if(e)retire(e,0);
}
static void release_endpoints(void){
    while(used)retire(endpoints+__builtin_ctz(used),1);
    net_host.pending=0;
}
static int failed(Endpoint *e){retire(e,1);return -1;}
static err_t writable(void *arg,struct tcp_pcb *pcb,u16_t len){
    (void)len;
    tcp_sent(pcb,NULL);
    signal_event(arg,NET_WRITE);
    return ERR_OK;
}
static void attach_client(Endpoint *e,struct tcp_pcb *pcb){
    attach(&e->stream,pcb);
    e->stream.notify=signal_event;
}
static err_t accept_client(void *arg,struct tcp_pcb *pcb,err_t err){
    Endpoint *listener=arg;
    if(!pcb||err!=ERR_OK)return ERR_VAL;
    Endpoint *e=reserve(CLIENT);
    if(!e){tcp_abort(pcb);return ERR_ABRT;}
    attach_client(e,pcb);
    e->parent=listener->id;
    e->peer=(NetAddress){lwip_ntohl(pcb->remote_ip.addr),pcb->remote_port};
    signal_event(listener,NET_ACCEPT);
    return ERR_OK;
}
static int net_listen(unsigned port){
    if(!port||port>65535||port==2222||net_host.listeners>=2)return -1;
    Endpoint *e=reserve(LISTENER);
    if(!e)return -1;
    struct tcp_pcb *pcb=tcp_new();
    if(!pcb)return failed(e);
    if(tcp_bind(pcb,&nic.ip_addr,port)!=ERR_OK||
       !(e->listener=tcp_listen_with_backlog(pcb,ENDPOINTS))){
        tcp_close(pcb);return failed(e);
    }
    tcp_arg(e->listener,e);tcp_accept(e->listener,accept_client);
    return e->id;
}
static int net_accept(int id,NetAddress *peer){
    Endpoint *listener=lookup(id),*found=NULL;
    if(!listener||listener->kind!=LISTENER)return -1;
    for(unsigned m=used;m;m&=m-1){
        Endpoint *e=endpoints+__builtin_ctz(m);
        if(e->parent!=id)continue;
        if(found){signal_event(listener,NET_ACCEPT);break;}
        found=e;
    }
    if(!found)return 0;
    found->parent=0;
    if(peer)*peer=found->peer;
    if(found->events)signal_event(found,0);
    return found->id;
}
static err_t client_connected(void *arg,struct tcp_pcb *pcb,err_t err){
    (void)pcb;
    Endpoint *e=arg;
    e->connecting=0;
    signal_event(e,err==ERR_OK?NET_WRITE:NET_ERROR);
    return err;
}
// ARP resolution sleeps until a matching response or the next retry.
static int start_route(Endpoint *e){
    int rc=lab_neighbor(e->kind==DATAGRAM?e->destination:e->peer.ip,&e->hop);
    if(!rc){
        if(e->retries++==3)return -1;
        resolving|=bit(e);
        sys_timeout(1000,retry_route,e);
    }else if(rc>0&&e->kind==CLIENT){
        ip_addr_t addr={.addr=lwip_htonl(e->peer.ip)};
        if(tcp_connect(e->stream.pcb,&addr,e->peer.port,client_connected)!=ERR_OK)return -1;
    }
    return rc;
}
static void retry_route(void *arg){
    Endpoint *e=arg;
    resolving&=~bit(e);
    int rc=start_route(e);
    if(rc<0)signal_event(e,NET_ERROR);
    else if(rc&&e->kind==DATAGRAM)signal_event(e,NET_WRITE);
}
static void neighbor_ready(unsigned hop){
    for(unsigned m=resolving;m;m&=m-1){
        Endpoint *e=endpoints+__builtin_ctz(m);
        if(e->hop==hop){sys_untimeout(retry_route,e);retry_route(e);}
    }
}
static int net_connect(unsigned ip,unsigned port){
    if(!port||port>65535||!ip||ip==UINT32_MAX)return -1;
    Endpoint *e=reserve(CLIENT);
    if(!e)return -1;
    struct tcp_pcb *pcb=tcp_new();
    if(!pcb)return failed(e);
    attach_client(e,pcb);
    e->connecting=1;
    e->peer=(NetAddress){ip,port};
    return start_route(e)<0?failed(e):e->id;
}
static int net_read(int id,void *dst,unsigned size){
    Endpoint *e=lookup(id);
    if(!e||e->kind!=CLIENT||!dst||!size)return -1;
    int n=pull(&e->stream,dst,size);
    if(e->stream.input)signal_event(e,NET_READ);
    else if(n>0&&e->stream.eof)signal_event(e,NET_END);
    return n;
}
static int net_write(int id,const void *src,unsigned size){
    Endpoint *e=lookup(id);
    if(!e||e->kind!=CLIENT||!src||!size||!e->stream.pcb)return -1;
    if(e->connecting)return 0;
    int n=push(&e->stream,src,size);
    if(n>=0&&(unsigned)n<size){
        struct tcp_pcb *pcb=e->stream.pcb;
        if(!pcb->unacked&&!pcb->unsent)return -1;
        tcp_sent(pcb,writable);
    }
    return n;
}
static void datagram(void *arg,struct udp_pcb *pcb,struct pbuf *p,const ip_addr_t *src,u16_t port){
    (void)pcb;
    Endpoint *e=arg;
    if(e->stream.input){pbuf_free(p);return;}
    e->stream.input=p;
    e->peer=(NetAddress){lwip_ntohl(src->addr),port};
    signal_event(e,NET_READ);
}
static int net_bind(unsigned port){
    if(!port||port>65535||port==68||net_host.udp>=4)return -1;
    Endpoint *e=reserve(DATAGRAM);
    if(!e)return -1;
    e->udp=udp_new();
    if(!e->udp||udp_bind(e->udp,IP_ADDR_ANY,port)!=ERR_OK)return failed(e);
    udp_recv(e->udp,datagram,e);
    return e->id;
}
static int net_receive(int id,void *dst,unsigned size,NetAddress *peer){
    Endpoint *e=lookup(id);
    if(!e||e->kind!=DATAGRAM||!dst||!size)return -1;
    struct pbuf *p=e->stream.input;
    if(!p)return 0;
    if(peer)*peer=e->peer;
    int n=p->tot_len>size?-2:pbuf_copy_partial(p,dst,p->tot_len,0);
    pbuf_free(p);e->stream.input=NULL;
    return n?n:-3;
}
static int net_send(int id,const void *src,unsigned size,unsigned ip,unsigned port){
    Endpoint *e=lookup(id);
    if(!e||e->kind!=DATAGRAM||!src||!size||size>1472||!ip||!port||port>65535)return -1;
    if(resolving&bit(e))return 0;
    e->destination=ip;e->retries=0;
    int rc=start_route(e);
    if(rc<=0)return rc;
    struct pbuf *p=pbuf_alloc(PBUF_TRANSPORT,size,PBUF_RAM);
    if(!p)return -1;
    ip_addr_t addr={.addr=lwip_htonl(ip)};
    err_t err=pbuf_take(p,src,size);
    if(!err)err=udp_sendto(e->udp,p,&addr,port);
    pbuf_free(p);
    return err?-1:(int)size;
}
// One service datagram stream. lwIP filters the peer and verifies UDP.
// Never retain a packet beyond this callback or invoke an app here.
static struct udp_pcb *service_udp;
static void (*service_rx)(const uint8_t *,unsigned);
static void service_packet(void *arg,struct udp_pcb *pcb,struct pbuf *p,
                           const ip_addr_t *src,u16_t port){
    (void)arg;(void)pcb;(void)src;(void)port;
    if(p->len==p->tot_len)service_rx(p->payload,p->len);
    else{
        uint8_t tmp[1472];
        if(p->tot_len<=sizeof tmp&&pbuf_copy_partial(p,tmp,p->tot_len,0)==p->tot_len)
            service_rx(tmp,p->tot_len);
    }
    pbuf_free(p);
}
static int service_reply(const void *data,unsigned n){
    if(!service_udp||!data||!n||n>1472)return 0;
    struct pbuf *p=pbuf_alloc(PBUF_TRANSPORT,n,PBUF_RAM);
    if(!p)return 0;
    int ok=pbuf_take(p,data,n)==ERR_OK&&udp_send(service_udp,p)==ERR_OK;
    pbuf_free(p);
    return ok;
}
static int subscribe_udp(uint32_t peer,unsigned port,void (*rx)(const uint8_t *,unsigned)){
    if(!rx){
        if(service_udp){udp_remove(service_udp);net_host.udp--;}
        service_udp=NULL;service_rx=NULL;
        return 1;
    }
    if(service_udp||!peer||port<1024||port>65535||net_host.udp>=4)return 0;
    ip_addr_t ip={.addr=lwip_htonl(peer)};
    struct udp_pcb *u=udp_new();
    if(!u)return 0;
    if(udp_bind(u,IP_ADDR_ANY,port)!=ERR_OK||udp_connect(u,&ip,port)!=ERR_OK){
        udp_remove(u);return 0;
    }
    service_udp=u;service_rx=rx;net_host.udp++;
    udp_recv(u,service_packet,NULL);
    return 1;
}
static int bound_port(unsigned proto,unsigned port){
    if(proto==17&&service_udp&&service_udp->local_port==port)return 1;
    for(unsigned m=used;m;m&=m-1){
        Endpoint *e=endpoints+__builtin_ctz(m);
        if(proto==17){
            if(e->udp&&e->udp->local_port==port)return 1;
        }else{
            struct tcp_pcb *pcb=e->listener?e->listener:e->stream.pcb;
            if(pcb&&pcb->local_port==port)return 1;
        }
    }
    // The app handle is gone after close, but lwIP may still need the
    // final ACK and FIN. Never reopen a service port via this path.
    if(proto==6&&port!=2222){
        for(struct tcp_pcb *p=tcp_active_pcbs;p;p=p->next)
            if(p->local_port==port&&p->state>=FIN_WAIT_1&&p->state!=CLOSE_WAIT)return 1;
    }
    return 0;
}
static const NativeNetwork socket_api={
    net_listen,net_accept,net_connect,net_read,net_write,
    net_bind,net_receive,net_send,net_close,next_event
};
static unsigned connections(void){
    unsigned count=0;
    for(struct tcp_pcb *p=tcp_active_pcbs;p;p=p->next)
        if(p->state==ESTABLISHED||p->state==CLOSE_WAIT)count++;
    return count;
}
static void endpoints_start(void){
    net_host.connections=connections;net_host.subscribe=subscribe_udp;net_host.reply=service_reply;
    net_host.api=&socket_api;net_host.release=release_endpoints;
    net_host.bound=bound_port;net_host.resolved=neighbor_ready;
    net_host.pending=net_host.subscribed;
}
static void endpoints_stop(void){
    void (*rx)(const uint8_t *,unsigned)=service_rx;
    subscribe_udp(0,0,NULL);
    net_host.subscribe=NULL;net_host.reply=NULL;
    if(rx)rx(NULL,0);
    release_endpoints();
    net_host.connections=NULL;
    net_host.api=NULL;net_host.release=NULL;
    net_host.bound=NULL;net_host.resolved=NULL;
    net_host.pending=net_host.subscribed;
}
