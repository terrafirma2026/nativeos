static unsigned acks,icmp_out;
// Fold the half-lease once when DHCP commits. Both RX and idle use the
// same wrap-safe deadline, even for an unusually long lease.
static UINT64 lease_due;
static inline UINT64 renewal_tick(UINT64 start,UINT32 seconds){
    UINT64 duration=ticks_seconds(seconds/2);
    return start+(duration>INT64_MAX?INT64_MAX:duration);
}
static int session_ended;
#include "drivers/network/ethernet/events.h"
static int wired_receive(UINT8 **out,int tcp){
    if(session_ended)return -1;
    UINT64 now=ticks();
    if(quiet_until&&ether_quiet(now))return 0;
    if(!tick_before(now,lease_due)||!ether_online()){
        session_ended=1;
        return -1;
    }
    // Admit a TCP frame when the driver can also send an ACK.
    if(tcp&&!tx_credit())return 0;
    return receive(out);
}
static int wired_reply(UINT8 *packet,UINTN n){
    UINTN ans=respond(packet,n);
    int echo=ans&&be16(packet+12)==0x0800;
    if(ans&&send_reply(ans)&&echo)icmp_out++;
    release_rx();
    return 0;
}
