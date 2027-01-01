#define main packet_tests
#include "wire_test.c"
#undef main
typedef uint64_t UINT64;
static const UINT64 hz=1000;
static unsigned sends;
static UINT8 *tx_buffer(void){return tx;}
static int send(UINTN n){assert(n==342);sends++;return 1;}
static UINT32 lease_id(UINT64 now){return (UINT32)now;}
#include "network/lease.h"
int main(void){
    test_nic();
    forget_lease();
    dhcp_step(1,rx,0);
    assert(wired.phase==NET_OFFER&&wired.deadline==2001&&sends==1);
    dhcp_step(100,rx,0);assert(sends==1);
    dhcp_step(2001,rx,0);dhcp_step(6001,rx,0);dhcp_step(14001,rx,0);
    assert(sends==3&&wired.phase==NET_RETRY&&wired.deadline==17001);
    dhcp_step(17001,rx,0);assert(!wired.direct&&wired.phase==NET_OFFER);
    reply(2);dhcp_step(17002,rx,342);
    assert(wired.phase==NET_ACK&&wired.addr&&!wired.lease);
    reply(5); // Delayed ACK from a network we just left.
    forget_lease();assert(!wired.addr&&!wired.lease&&!wired.server&&wired.phase==NET_LINK);
    dhcp_step(18000,rx,0);dhcp_step(18001,rx,342);
    assert(wired.phase==NET_OFFER&&!wired.addr&&!wired.lease);
    for(unsigned i=0;i<50;i++){
        UINT64 t=20000+i*100;
        forget_lease();dhcp_step(t,rx,0);
        reply(2);dhcp_step(t+1,rx,342);
        assert(wired.phase==NET_ACK&&wired.addr&&!wired.lease);
        reply(5);dhcp_step(t+2,rx,342);
        assert(wired.phase==NET_ONLINE&&wired.lease==600);
    }
    // Interleave the two transactions. A delayed ACK is valid in the
    // Ethernet retry gap, never after a disconnect or on the wrong MAC.
    forget_lease();dhcp_step(10,rx,0);
    IPv4Lease wifi;
    UINT8 radio[6]={2,4,6,8,10,12};
    lease_begin(&wifi,wired.xid,1);
    for(unsigned i=0;i<5;i++){
        assert(lease_retry(&wifi,10+i*2000,hz,LEASE_WIFI)==1);
        assert(wifi.deadline==2010+i*2000&&!lease_retry(&wifi,wifi.deadline-1,hz,LEASE_WIFI));
    }
    assert(lease_retry(&wifi,10010,hz,LEASE_WIFI)<0);
    assert(wired.attempt==1&&wired.deadline==2010);
    reply(2);
    assert(!lease_reply(rx,342,radio,&wifi));
    dhcp_step(11,rx,342);
    cp(rx+70,radio,6);put32(rx+58,0xc0a801e0);
    assert(lease_reply(rx,342,radio,&wifi)&&wifi.phase==NET_ACK&&!wifi.attempt&&!wifi.deadline);
    assert(lease_retry(&wifi,10011,hz,LEASE_WIFI)==1);
    dhcp_step(2011,rx,0);dhcp_step(6011,rx,0);dhcp_step(14011,rx,0);
    assert(wired.phase==NET_RETRY&&wifi.phase==NET_ACK&&wifi.deadline==12011);
    reply(5);
    UINT8 *o=rx+42+255;
    o[0]=1;o[1]=4;put32(o+2,0xffffff00);
    o[6]=3;o[7]=4;put32(o+8,0xc0a80101);
    o[12]=6;o[13]=4;put32(o+14,0xc0a80102);o[18]=255;
    dhcp_step(14012,rx,342);
    assert(wired.phase==NET_ONLINE&&wired.route.mask==0xffffff00);
    assert(wired.route.gateway==0xc0a80101&&wired.route.dns==0xc0a80102&&!wifi.route.dns);
    cp(rx+70,radio,6);put32(rx+58,wifi.addr);put32(o+14,0xc0a80103);
    assert(lease_reply(rx,342,radio,&wifi)&&wifi.phase==NET_ONLINE&&wifi.lease==600);
    assert(wired.addr!=wifi.addr&&wired.route.dns==0xc0a80102);
    forget_lease();
    assert(!wired.route.dns&&!wired.route.mask&&!wired.route.gateway&&wifi.route.dns==0xc0a80103);
    puts("PASS independent wired/Wi-Fi retries, late ACK, routes, stale ACK rejection and 50 reconnects");
}
