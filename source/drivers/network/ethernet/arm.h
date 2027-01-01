// Controller front ends own DMA. The shared IPv4 layer returns the length
// of an in-place ARP or echo reply. Zero leaves the descriptor free to rearm.
static inline UINT32 lease_id(UINT64 now){return rng_transaction((UINT32)now);}
#include "network/lease.h"
#include "boot/arm64/network.h"

static void arm_link_down(void){
    arm_link_lost();
    forget_lease();
    net.due=0;
    net.mbps=0;
}
static void arm_lease_timer(uint64_t now){
    if(!net.due||now<net.due)return;
    if(wired.phase==NET_ONLINE){arm_link_lost();forget_lease();}
    dhcp_step(now,NULL,0);
    net.due=wired.deadline;
}
static size_t arm_frame(uint8_t *p,unsigned n,uint64_t now){
    if(wired.phase==NET_ONLINE)return arm_ip_input(p,n)?0:respond(p,n);
    if(wired.phase!=NET_LINK){
        dhcp_step(now,p,n);
        net.due=wired.deadline;
        if(wired.phase==NET_ONLINE){
            net.due=now+hz*(wired.lease/2);
            arm_log("Ethernet DHCP bound\n");
        }
    }
    return 0;
}
static void arm_link_status(void){
    arm_network(wired.phase,wired.phase==NET_ONLINE?wired.addr:0,net.mbps);
}
