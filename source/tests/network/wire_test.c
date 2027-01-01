#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef size_t UINTN;
#include "network/wire.h"
#include "nic.h"
static void reply(UINT8 type){
    IPv4Lease base;
    lease_begin(&base,wired.xid,wired.direct);
    lease_request(rx,mac,&base);UINT8 *b=rx+42;
    put16(rx+34,67);put16(rx+36,68);b[0]=2;b[242]=type;
    put32(b+16,0xc0a801df);b[243]=54;b[244]=4;put32(b+245,0xc0a80101);
    b[249]=51;b[250]=4;put32(b+251,600);b[255]=255;
}
static UINT16 reference_sum(const UINT8 *p,unsigned n){
    UINT32 sum=0;
    for(unsigned i=0;i<n;i++)sum+=(UINT32)p[i]<<(i&1?0:8);
    while(sum>>16)sum=(sum&65535)+(sum>>16);
    return (UINT16)~sum;
}
static void echo_lengths(const UINT8 *peer){
    for(unsigned i=0;i<=1474;i++){
        unsigned size=i<2?0:i-2,n=42+size;
        zero(rx,n);cp(rx,mac,6);cp(rx+6,peer,6);put16(rx+12,0x800);
        rx[14]=0x45;put16(rx+16,n-14);rx[22]=i;rx[23]=1;
        put32(rx+26,wired.server);put32(rx+30,wired.addr);
        put16(rx+24,reference_sum(rx+14,20));rx[34]=8;
        if(i==1)put16(rx+38,65535);
        for(unsigned k=0;k<size;k++)rx[42+k]=k*37+i;
        put16(rx+36,reference_sum(rx+34,n-34));
        rx[n-1]^=1;
        assert(!respond(rx,n)&&rx[34]==8&&get32(rx+30)==wired.addr);
        rx[n-1]^=1;
        assert(respond(rx,n)==n&&rx[22]==64&&!rx[34]);
        UINT16 ip=be16(rx+24),icmp=be16(rx+36);
        put16(rx+24,0);put16(rx+36,0);
        assert(ip==reference_sum(rx+14,20)&&icmp==reference_sum(rx+34,n-34));
        if(i<2)assert(icmp==(i?0:65535));
    }
    puts("PASS echo payload lengths 0..1472, all TTLs, corrupt requests and both checksum zeros");
}
int main(void){
    UINT8 words[1518];
    for(unsigned i=0;i<sizeof words;i++)words[i]=(i%7)?255:i;
    for(unsigned off=0;off<4;off++)for(unsigned n=0;n<=1514;n++){
        UINT32 sum=(UINT16)~reference_sum(words+off,n);
        assert(checksum(words+off,n,0x2ffff)==checksum_fold(sum+0x2ffff));
    }
    test_nic();
    lease_begin(&wired,0x55669922,1);
    assert(lease_request(tx,mac,&wired)==342&&tx[52]==0&&!checksum(tx+14,20,0));
    wired.phase=NET_ACK;
    assert(lease_request(tx,mac,&wired)==342&&tx[52]==0&&!checksum(tx+14,20,0));
    lease_begin(&wired,0x55669922,0);
    assert(lease_request(tx,mac,&wired)==342&&tx[52]==128);
    reply(2);rx[46]^=1;assert(!lease_reply(rx,342,mac,&wired));rx[46]^=1;
    for(int i=0;i<342;i++)assert(!lease_reply(rx,i,mac,&wired));
    assert(lease_reply(rx,342,mac,&wired));assert(wired.addr==0xc0a801df&&wired.server==0xc0a80101);
    assert(lease_request(tx,mac,&wired)==342&&tx[284]==3&&get32(tx+296)==wired.addr&&get32(tx+302)==wired.server);
    reply(5);rx[42+245]^=1;assert(!lease_reply(rx,342,mac,&wired));rx[42+245]^=1;
    assert(lease_reply(rx,342,mac,&wired)&&wired.lease==600);
    wired.lease=0;wired.phase=NET_ACK;
    reply(5);rx[61]^=1;assert(!lease_reply(rx,342,mac,&wired));rx[61]^=1;
    assert(lease_reply(rx,342,mac,&wired)&&wired.server==0xc0a80101&&wired.lease==600);
    UINT8 peer[]={2,4,7,9,11,13};
    zero(rx,2048);cp(rx,broadcast,6);cp(rx+6,peer,6);put16(rx+12,0x806);
    put16(rx+14,1);put16(rx+16,0x800);put16(rx+18,0x604);put16(rx+20,1);
    cp(rx+22,peer,6);put32(rx+28,wired.server);put32(rx+38,wired.addr);
    assert(respond(rx,42)==42&&eq(rx,peer,6)&&get32(rx+28)==wired.addr&&get32(rx+38)==wired.server&&be16(rx+20)==2);
    zero(rx,2048);cp(rx,mac,6);cp(rx+6,peer,6);put16(rx+12,0x800);
    rx[14]=0x45;put16(rx+16,43);rx[22]=57;rx[23]=1;put32(rx+26,wired.server);put32(rx+30,wired.addr);
    put16(rx+24,checksum(rx+14,20,0));rx[34]=8;rx[56]=5;put16(rx+36,checksum(rx+34,23,0));
    assert(respond(rx,57)==57 && !checksum(rx+14,20,0)&& !checksum(rx+34,23,0)&& rx[34]==0&&get32(rx+30)==wired.server);
    rx[34]=8;rx[56]++;assert(!respond(rx,57));
    echo_lengths(peer);
    for(int t=0;t<50000;t++){
        reply(2);for(int i=0;i<9;i++)rx[rand()%342]=rand();
        wired.phase=(t&1)?NET_ACK:NET_OFFER;
        UINTN n=rand()%2049;lease_reply(rx,n,mac,&wired);respond(rx,n);
    }
    puts("PASS: DHCP, truncation, ARP, ICMP, 50000 mutated packets");
}
