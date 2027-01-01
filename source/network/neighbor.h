// Shared ARP resolution for the catalogue and application traffic.
typedef struct {
    UINT32 hop;
    UINT8 hw[6],ready,attempt;
    UINT64 retry;
} Neighbor;
static int ip_unicast(UINT32 ip){
    return ip&&ip!=wired.addr&&ip>>24&&ip>>24!=127&&ip>>24<224;
}
static UINT32 next_hop(UINT32 target){
    UINT32 mask=wired.route.mask,h=~mask;
    if(!ip_unicast(target)||!mask||(h&(h+1)))return 0;
    UINT32 hop=((target^wired.addr)&mask)?wired.route.gateway:target;
    if(!ip_unicast(hop)||((hop^wired.addr)&mask)||(hop|mask)==0xffffffffu)return 0;
    return hop;
}
static int resolve_hop(Neighbor *r){
    UINT32 hop=r->hop;
    if(r->ready)return 1;
    UINT64 now=ticks();
    if(r->attempt&&tick_before(now,r->retry))return 0;
    if(r->attempt>=3)return -1;
    UINT8 *pkt=tx_buffer();
    if(!pkt)return 0;
    cp(pkt,broadcast,6);cp(pkt+6,mac,6);
    put16(pkt+12,0x806);put16(pkt+14,1);put16(pkt+16,0x800);
    put16(pkt+18,0x604);put16(pkt+20,1);cp(pkt+22,mac,6);
    put32(pkt+28,wired.addr);zero(pkt+32,6);put32(pkt+38,hop);
    if(send(42)){r->retry=now+hz;r->attempt++;}
    return 0;
}
static int arp_answer(Neighbor *r,const UINT8 *p){
    if(be16(p+12)!=0x806||be16(p+14)!=1||be16(p+16)!=0x800||
       be16(p+18)!=0x604||be16(p+20)!=2||get32(p+28)!=r->hop||
       get32(p+38)!=wired.addr||!eq(p+32,mac,6)||!eq(p+22,p+6,6)||
       (p[6]&1)||eq(p+6,mac,6))return 0;
    cp(r->hw,p+6,6);r->ready=1;
    return 1;
}
