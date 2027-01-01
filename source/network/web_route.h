// The active outbound socket has its own next hop. It never learns from
// the SSH reply cache and a lease change destroys the route.
#include "neighbor.h"
static unsigned web_online;
static enum { WEB_IDLE,WEB_PENDING,WEB_ACTIVE,WEB_READY } web_state;
typedef struct { Neighbor link; UINT32 target; UINT16 port,dns_port; } WebRoute;
static WebRoute outbound;
static int web_network(void){
    UINT32 h=~wired.route.mask;
    return wired.route.mask&&!(h&(h+1))&&ip_unicast(wired.route.dns);
}
int lab_web_route(UINT32 target,UINT16 port){
    if(!ip_unicast(target)||!web_network())return -1;
    UINT32 hop=next_hop(target);
    if(!hop)return -1;
    if(hop!=outbound.link.hop)outbound=(WebRoute){.link.hop=hop};
    outbound.target=target;
    outbound.port=port;
    return resolve_hop(&outbound.link);
}
static int web_input(const UINT8 *p,UINTN n){
    if(!outbound.link.hop||n<42||!eq(p,mac,6))return 0;
    if(!outbound.link.ready){
        arp_answer(&outbound.link,p);
        return 0;
    }
    // The outbound neighbor need not be the inbound router (proxy ARP
    // and asymmetric routing). Match the destination MAC and exact flow.
    if((p[6]&1)||eq(p+6,mac,6)||get32(p+26)!=outbound.target||get32(p+30)!=wired.addr)return 0;
    int tcp=outbound.port!=0;
    int len=ipv4(p,n,tcp?6:17);
    if(len<(tcp?20:8)||len>1480||be16(p+34)!=(tcp?443:53)||
       be16(p+36)!=(tcp?outbound.port:outbound.dns_port))return 0;
    return len+20;
}
static int web_output(UINT8 *p,UINTN n){
    int tcp=outbound.port!=0;
    if(!outbound.link.ready||n<(tcp?40:28)||n>1500||p[14]!=0x45||p[23]!=(tcp?6:17)||
       get32(p+26)!=wired.addr||get32(p+30)!=outbound.target||be16(p+36)!=(tcp?443:53))return 0;
    if(tcp&&be16(p+34)!=outbound.port)return 0;
    if(!tcp)outbound.dns_port=be16(p+34);
    cp(p,outbound.link.hw,6);cp(p+6,mac,6);put16(p+12,0x800);
    return 1;
}
