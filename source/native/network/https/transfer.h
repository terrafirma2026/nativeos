// The DNS and TLS state machines share the IP interface with SSH.
unsigned lab_web_start(void);
int lab_web_route(unsigned,uint16_t);
void lab_web_finish(unsigned);
int native_tls_begin(const Byte *);
int native_tls_io(Byte **,unsigned *);
void native_tls_ack(int,unsigned);

enum { IDLE,RESOLVE,LOOKUP,ROUTE,CONNECT,TRANSFER };
static struct {
    Stream stream;
    unsigned phase,ip,port;
    uintptr_t generation;
    uint64_t deadline;
} web;
static void resolved(const char *name,const ip_addr_t *addr,void *arg){
    (void)name;
    if(web.phase!=LOOKUP||(uintptr_t)arg!=web.generation)return;
    web.ip=addr?lwip_ntohl(addr->addr):0;
    web.port=49152|(net_random()&16383);
    web.phase=ROUTE;
}
static err_t connected(void *arg,struct tcp_pcb *pcb,err_t err){
    (void)arg;(void)pcb;
    if(err==ERR_OK)web.phase=TRANSFER;
    return err;
}
static int web_end(unsigned error){
    detach(&web.stream,1);
    web.phase=IDLE;
    lab_web_finish(error);
    return 1;
}
static int web_step(void){
    if(!web.phase){
        web.ip=lab_web_start();
        if(!web.ip)return 0;
        web.phase=RESOLVE;
        web.deadline=lab_time()+18000;
    }
    if(lab_time()>=web.deadline)return web_end(5);
    if(next_check>web.deadline)next_check=web.deadline;
    ip_addr_t addr={.addr=lwip_htonl(web.ip)};
    if(web.phase==RESOLVE||web.phase==ROUTE){
        if(!web.ip)return web_end(2);
        int r=lab_web_route(web.ip,web.phase==RESOLVE?0:web.port);
        if(r!=1)return r?web_end(1):0;
    }
    switch(web.phase){
    case RESOLVE:{
        dns_setserver(0,&addr);
        web.phase=LOOKUP;
        void *key=(void *)++web.generation;
        err_t e=dns_gethostbyname("terrafirma2026.github.io",&addr,resolved,key);
        if(e==ERR_OK)resolved(NULL,&addr,key);
        else if(e!=ERR_INPROGRESS)return web_end(2);
        return 1;
    }
    case LOOKUP:return 0;
    case ROUTE:{
        struct tcp_pcb *pcb=tcp_new();
        if(!pcb)return web_end(3);
        attach(&web.stream,pcb);
        if(tcp_bind(pcb,&nic.ip_addr,web.port)||tcp_connect(pcb,&addr,443,connected))return web_end(3);
        web.phase=CONNECT;
        return 1;
    }
    case CONNECT:return web.stream.pcb?0:web_end(3);
    case TRANSFER:{
        Byte seed[32];
        random_bytes(seed,sizeof seed);
        int r=native_tls_begin(seed);
        sodium_memzero(seed,sizeof seed);
        if(r!=1)return web_end(4);
        web.phase++;
        return 1;
    }
    default:{
        Byte *p=NULL;unsigned n=0;
        int op=native_tls_io(&p,&n);
        if(!op)return web_end(0);
        if(op==3)return 1;
        if((op!=1&&op!=2)||!p||!n||n>32768)return web_end(4);
        int cnt=op==1?push(&web.stream,p,n):pull(&web.stream,p,n);
        if(cnt<=0)return cnt?web_end(3):0;
        native_tls_ack(op,cnt);
        return 1;
    }}
}
