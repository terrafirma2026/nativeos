#include "network/return_path.h"
#include "network/web_route.h"
#include "app_route.h"
static int route_input(const UINT8 *packet,UINTN n){
    // Echo requests go straight to wired_reply for full IP/ICMP validation.
    if(n>=34&&be16(packet+12)==0x0800&&packet[23]==1)return 0;
    int len=tcp_input(packet,n);
    if(!len&&web_state==WEB_ACTIVE)len=web_input(packet,n);
    return len?len:app_input(packet,n);
}
static int route_send(UINT8 *p,UINTN n){
    if(n<28)return 0;
    // An app may query the same resolver as the Store. Only the Store's
    // own DNS packet may register its ephemeral return port.
    if(p[23]==6&&be16(p+34)==2222)return tcp_output(p,n)&&send(n+14);
    if(web_state==WEB_ACTIVE&&!(p[23]==17&&net_host.udp&&net_host.bound(17,be16(p+34)))&&
       web_output(p,n))return send(n+14);
    return app_output(p,n)&&send(n+14);
}
static void route_start(void){
    __builtin_memset(neighbors,0,sizeof neighbors);
    net_host.mask=wired.route.mask;
    lab_listen();
}
