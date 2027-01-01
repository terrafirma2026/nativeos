// Exercise the example and real lwIP callbacks on a private TUN interface.
#define main tun_server
#define lab_service tun_service
#include "../../services/console/tun.c"
#undef main
#undef lab_service
_Alignas(16) volatile unsigned char __nx_mail[464];
#define main http_window
#include "../../dev/examples/http.c"
#undef main

static int udp,client;
static int next(unsigned *events){
    const NativeNetwork *api=net_host.api;
    int id=api->next(events);
    if(id==udp){
        char b[32];NetAddress from;
        int n=api->receive(id,b,sizeof b,&from);
        assert(n>0&&from.ip==0xc0000201);
        if(*b=='c'){
            client=api->connect(from.ip,9090);assert(client>0);
        }else if(*b=='p')net_host.paused=!net_host.paused;
        assert(api->send(id,b,n,from.ip,from.port)==n);
    }else if(id&&id==client){
        assert(*events&NET_WRITE);
        assert(api->write(id,"Native",6)==6);
        api->close(id);client=0;
    }else return id;
    return 0;
}
int lab_service(int resume){
    (void)resume;
    static NativeNetwork demo;
    if(!udp){
        const NativeNetwork *api=net_host.api;
        assert(api&&api->listen(2222)<0&&api->bind(68)<0);
        int old=api->bind(9091);
        assert(old>0&&api->bind(9091)<0);
        net_host.release();
        udp=api->bind(9091);
        assert(udp>0&&old!=udp&&api->send(old,"x",1,1,1)<0);
        demo=*api;demo.next=next;
        NW_NET->api=&demo;
        net_host.pending=1;
    }
    if(net_host.pending){
        assert(!borrowed);
        net_host.pending=0;
        NW_MAIL->event=NW_NETWORK;
        assert(!http_window()&&listener>0);
    }
    return 0;
}
int main(void){
    rx_check=RX_VERIFIED;
    return tun_server();
}
