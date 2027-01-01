#include <stdint.h>
#include "phase.h"
static UINT16 be16(const UINT8 *s) { return ((UINT16)s[0]<<8)|s[1]; }
static void put16(UINT8 *s,UINT16 x) { s[0]=x>>8; s[1]=x; }
static UINT16 checksum_fold(UINT32 sum){
    sum=(sum&65535)+(sum>>16);
    return (UINT16)~((sum&65535)+(sum>>16));
}
static UINT16 checksum(const UINT8 *s,UINTN n,UINT32 sum) {
    // Sum two network words per load. Fold the carries once per packet.
    // memcpy permits unaligned headers on every supported CPU.
    uint64_t pairs=0;
    while(n>=4){
        UINT32 v;
        __builtin_memcpy(&v,s,4);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
        v=__builtin_bswap32(v);
#endif
        pairs+=v;s+=4;n-=4;
    }
    sum+=(UINT16)pairs+(UINT32)(pairs>>16);
    if(n>=2){sum+=be16(s);s+=2;n-=2;}
    if (n) sum+=s[0]<<8;
    return checksum_fold(sum);
}
static UINT8 mac[6]; // Populated from the selected controller.
static void cp(UINT8 *d,const UINT8 *s,UINTN n){while(n--)*d++=*s++;}
static int eq(const UINT8 *a,const UINT8 *b,UINTN n){while(n--)if(*a++!=*b++)return 0;return 1;}
static void zero(UINT8 *p,UINTN n){while(n--)*p++=0;}
static void put32(UINT8 *s,UINT32 v){ put16(s,v>>16);put16(s+2,v); }
static UINT32 get32(const UINT8 *s){return ((UINT32)be16(s)<<16)|be16(s+2);}
static const UINT8 broadcast[6]={255,255,255,255,255,255};
typedef struct {UINT32 mask,gateway,dns;} LeaseRoute;
// One acquisition per interface. Only the matching ACK publishes a route.
typedef struct {
    uint64_t deadline;
    UINT32 xid,addr,server,lease;
    LeaseRoute route;
    NetPhase phase;
    UINT8 attempt,direct;
} IPv4Lease;
static IPv4Lease wired;
static inline void lease_begin(IPv4Lease *ip,UINT32 xid,UINT8 direct){
    *ip=(IPv4Lease){.phase=NET_OFFER,.xid=xid,.direct=direct};
}
// Ethernet backs off 2/4/8s. Wi-Fi allows five fixed 2s attempts per phase.
enum {LEASE_WIRED,LEASE_WIFI};
static inline int lease_retry(IPv4Lease *ip,uint64_t now,uint64_t hz,int link){
    if(ip->attempt&&(int64_t)(now-ip->deadline)<0)return 0;
    if(ip->attempt>=(link==LEASE_WIFI?5:3))return -1;
    ip->deadline=now+((2*hz)<<(link==LEASE_WIFI?0:ip->attempt));
    ip->attempt++;
    return 1;
}
static UINTN lease_request(UINT8 *tx,const UINT8 *mac,const IPv4Lease *ip4){
    int selecting=ip4->phase==NET_ACK;
    zero(tx,342);
    cp(tx,broadcast,6); cp(tx+6,mac,6); put16(tx+12,0x0800);
    UINT8 *ip=tx+14,*udp=tx+34,*b=tx+42;
    ip[0]=0x45; put16(ip+2,328);ip[8]=64;ip[9]=17;
    cp(ip+16,broadcast,4);put16(ip+10,checksum(ip,20,0));
    put16(udp,68); put16(udp+2,67); put16(udp+4,308);
    b[0]=1;b[1]=1;b[2]=6;b[10]=ip4->direct?0:128;
    put32(b+4,ip4->xid);cp(b+28,mac,6);
    put32(b+236,0x63825363);
    UINT8 *o=b+240;
    *o++=53;*o++=1;*o++=selecting?3:1;
    *o++=61;*o++=7;*o++=1;cp(o,mac,6);o+=6;
    if(selecting){
        *o++=50;*o++=4;put32(o,ip4->addr);o+=4;
        *o++=54;*o++=4;put32(o,ip4->server);o+=4;
    }
    *o++=55;*o++=4;*o++=1;*o++=3;*o++=6;*o++=51;*o=255;
    return 342;
}
static int ipv4(const UINT8 *rx,UINTN n,UINT8 protocol){
    const UINT8 *ip=rx+14;
    if(n<34||be16(rx+12)!=0x0800||ip[0]!=0x45||ip[9]!=protocol||
       (be16(ip+6)&0x3fff)||checksum(ip,20,0))return 0;
    UINTN len=be16(ip+2);
    return len>=20 && len+14<=n?(int)len-20:0;
}
static int lease_reply(const UINT8 *rx,UINTN n,const UINT8 *mac,IPv4Lease *state){
    int selecting=state->phase!=NET_OFFER;
    if(selecting&&state->phase!=NET_ACK&&!(state->phase==NET_RETRY&&state->addr))return 0;
    LeaseRoute route={0};
    int ul=ipv4(rx,n,17);
    const UINT8 *udp=rx+34,*b=rx+42;
    if(ul<248 || be16(udp)!=67 || be16(udp+2)!=68 || be16(udp+4)!=ul ||
       (be16(udp+6) && checksum(udp,ul,17+ul+be16(rx+26)+be16(rx+28)+be16(rx+30)+be16(rx+32))) ||
       b[0]!=2||b[1]!=1||b[2]!=6||get32(b+4)!=state->xid||!eq(b+28,mac,6)||
       get32(b+236)!=0x63825363)return 0;
    UINT32 ip=get32(b+16),sid=0,ttl=0;
    UINT8 type=0;
    for(int i=240;i<ul-8;){
        UINT8 t=b[i++];
        if(!t)continue;
        if(t==255)break;
        if(i>=ul-8)return 0;
        int count=b[i++];
        if(i+count>ul-8)return 0;
        if(t==53 && count==1)type=b[i];
        if(t==54 && count==4)sid=get32(b+i);
        if(t==51 && count==4)ttl=get32(b+i);
        if(t==1&&count==4)route.mask=get32(b+i);
        if(t==3&&count>=4&&!(count%4))route.gateway=get32(b+i);
        if(t==6&&count>=4&&!(count%4))route.dns=get32(b+i);
        i+=count;
    }
    if(!sid||!b[16]||b[16]>=224||b[16]==127)return 0;
    if(!selecting&&type==2){
        state->server=sid;state->addr=ip;state->phase=NET_ACK;
    }else if(selecting&&type==5&&state->addr==ip&&sid==state->server&&ttl>=10){
        state->route=route;state->lease=ttl;state->phase=NET_ONLINE;
    }else return 0;
    state->attempt=0;state->deadline=0;
    return 1;
}
// Only answer ARP for this lease and unicast ICMP echo. No command handler.
static UINTN lease_respond(UINT8 *rx,UINTN n,const UINT8 *mac,UINT32 addr){
    if(n<42 || n>1514 || (rx[6]&1) || eq(rx+6,mac,6))return 0;
    if(be16(rx+12)==0x806 && be16(rx+14)==1 && be16(rx+16)==0x800 &&
       be16(rx+18)==0x604 && be16(rx+20)==1 && get32(rx+38)==addr && eq(rx+6,rx+22,6)){
        cp(rx,rx+6,6);cp(rx+6,mac,6);put16(rx+20,2);
        cp(rx+32,rx+22,10);
        cp(rx+22,mac,6);put32(rx+28,addr);
        return 42;
    }
    int len=ipv4(rx,n,1);
    if(len<8||!eq(rx,mac,6)||get32(rx+30)!=addr||!rx[26]||rx[26]>=224||
        be16(rx+34)!=0x800)return 0;
    // Echo reply type, code and checksum start at zero. Sum the remaining
    // bytes once and reuse that sum to validate the untouched request.
    UINT16 reply=checksum(rx+38,len-4,0);
    if(checksum_fold((UINT16)~reply+0x800u+be16(rx+36)))return 0;
    // Swapping addresses preserves the IPv4 sum. Only TTL changes (RFC 1624).
    UINT16 ip=checksum_fold((UINT16)~be16(rx+24)+(UINT16)~be16(rx+22)+0x4001u);
    cp(rx,rx+6,6);cp(rx+6,mac,6);
    cp(rx+30,rx+26,4);put32(rx+26,addr);rx[22]=64;
    put16(rx+24,ip);
    rx[34]=0;put16(rx+36,reply);
    return 34+len;
}
static UINTN respond(UINT8 *rx,UINTN n){
    return lease_respond(rx,n,mac,wired.addr);
}
