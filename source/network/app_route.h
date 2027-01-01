// Keep application neighbors separate from the two SSH return paths.
// A lease owns this small cache. No periodic scan or timer per idle peer.
enum { NEIGHBORS=NET_SLOTS };
static Neighbor neighbors[NEIGHBORS];
static Neighbor *neighbor(UINT32 hop,int create){
    Neighbor *slot=NULL;
    for(Neighbor *r=neighbors;r<neighbors+NEIGHBORS;r++){
        if(r->hop==hop)return r;
        if(!r->hop){if(!slot||slot->hop)slot=r;}
        else if((r->ready||r->attempt>=3)&&(!slot||(slot->hop&&tick_before(r->retry,slot->retry))))slot=r;
    }
    if(!create||!slot)return NULL;
    *slot=(Neighbor){.hop=hop};
    return slot;
}
int lab_neighbor(unsigned ip,unsigned *hop){
    if(ip==UINT32_MAX)return 1;
    *hop=next_hop(ip);
    if(!*hop)return -1;
    Neighbor *r=neighbor(*hop,1);
    if(!r)return -1;
    if(r->ready&&!tick_before(ticks(),r->retry))r->ready=r->attempt=0;
    int rc=resolve_hop(r);
    if(rc<0)*r=(Neighbor){0};
    return rc;
}
static int app_input(const UINT8 *p,UINTN n){
    if(n<42||!net_host.bound||(p[6]&1)||eq(p+6,mac,6))return 0;
    if(be16(p+12)==0x806){
        if(be16(p+20)!=2)return 0;
        Neighbor *r=neighbor(get32(p+28),0);
        if(r&&r->hop&&!r->ready&&r->attempt&&eq(p,mac,6)&&arp_answer(r,p)){
            r->retry=ticks()+60*hz;
            net_host.resolved(r->hop);
        }
        return 0;
    }
    unsigned proto=p[23],port=be16(p+36);
    if((proto!=6&&proto!=17)||!port)return 0;
    UINT32 dst=get32(p+30);
    if(dst==wired.addr){if(!eq(p,mac,6))return 0;}
    else if(proto!=17||dst!=UINT32_MAX||!eq(p,broadcast,6))return 0;
    if(!net_host.bound(proto,port))return 0;
    int len=ipv4(p,n,proto);
    if(len<(proto==6?20:8)||len>1480)return 0;
    UINT32 src=get32(p+26),hop=next_hop(src);
    if(!hop)return 0;
    // A local peer can supply the immediate return hop. Never replace a
    // resolved gateway using a packet from a different network.
    if(hop==src){
        Neighbor *r=neighbor(hop,1);
        if(r&&(!r->ready||!tick_before(ticks(),r->retry))){
            cp(r->hw,p+6,6);r->ready=1;r->retry=ticks()+60*hz;
        }
    }
    return len+20;
}
static int app_output(UINT8 *p,UINTN n){
    if(n<28||n>1500||p[14]!=0x45||get32(p+26)!=wired.addr||
       (p[23]!=6&&p[23]!=17)||(p[23]==6&&be16(p+34)==2222))return 0;
    UINT32 dst=get32(p+30);
    const UINT8 *hw=broadcast;
    if(dst!=UINT32_MAX){
        UINT32 hop=next_hop(dst);
        if(!hop)return 0;
        Neighbor *r=neighbor(hop,1);
        if(!r)return 0;
        if(!r->ready){resolve_hop(r);return 0;}
        hw=r->hw;
    }else if(p[23]!=17)return 0;
    cp(p,hw,6);cp(p+6,mac,6);put16(p+12,0x800);
    return 1;
}
