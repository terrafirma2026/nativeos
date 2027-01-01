// WPA2-PSK / CCMP-128, legacy non-QoS station. No WEP/TKIP downgrade.
extern void wifi_ptk(const UINT8 *,const UINT8 *,const UINT8 *,const UINT8 *,const UINT8 *,UINT8 *);
extern int wifi_mic(const UINT8 *,UINT8 *,UINTN,int);
extern int wifi_unwrap(const UINT8 *,const UINT8 *,UINTN,UINT8 *);
extern int wifi_ccmp(const UINT8 *,const UINT8 *,const UINT8 *,UINTN,UINT8 *,UINTN,int);
static const UINT8 snap[6]={170,170,3,0,0,0};
static int sta_crypt(const UINT8 *f,UINT8 *body,unsigned size,unsigned rx){
    // CCMP AAD masks retry, power management, more data and sequence bits.
    UINT8 ad[24]={f[0]&0x8f,f[1]&0xc7},nonce[13]={0};
    cp(ad+2,f+4,18);ad[20]=f[22]&15;
    int qos=f[0]&0x80;
    if(qos)nonce[0]=ad[22]=f[24]&15;
    cp(nonce+1,f+10,6);
    UINT64 pn=body[0]|(body[1]<<8)|((UINT64)iwl_le(body+4)<<16);
    for(unsigned i=0;i<6;i++)nonce[12-i]=pn>>(i*8);
    unsigned group=f[4]&1;
    UINT64 *last=&sta.rpn[group][qos?ad[22]:16];
    if(body[2]||body[3]!=(32|(group?sta.group_id<<6:0))||(rx&&pn<=*last))return 0;
    if(!wifi_ccmp(group?sta.keys.gtk:sta.keys.ptk+32,nonce,ad,qos?24:22,body+8,size,rx))return 0;
    if(rx)*last=pn;
    return 1;
}
static int sta_send(const UINT8 *ether,unsigned n){
    if(n<14||n>1514||sta.phase<STA_DHCP||sta.pn>=0xffffffffffffULL)return 0;
    UINT8 f[24]={8,65},b[1524]={0};
    cp(f+4,sta.ap.ap,6);cp(f+10,sta.local,6);cp(f+16,ether,6);
    UINT64 pn=++sta.pn;
    b[0]=pn;b[1]=pn>>8;b[3]=32;
    for(unsigned i=0;i<4;i++)b[i+4]=pn>>(16+i*8);
    cp(b+8,snap,6);cp(b+14,ether+12,n-12);
    if(!sta_crypt(f,b,n-6,0)||!sta_tx(0x4108,ether,b,n+10))return 0;
    sta.tx_ok++;return 1;
}
static void sta_dhcp(void){
    int due=lease_retry(&sta.ip,ticks(),hz,LEASE_WIFI);
    if(due<0){sta_stop("Wi-Fi / DHCP timeout");return;}
    if(!due)return;
    UINT8 b[342];
    radio->send(b,lease_request(b,sta.local,&sta.ip));
    wifi.status=sta.ip.phase==NET_ACK?"Wi-Fi / DHCP request":"Wi-Fi / DHCP discover";
}
static void sta_tick(void){
    if(sta.phase==STA_UP){
        if((ticks()-sta.expiry)/hz<sta.ip.lease)return;
        // Reacquire over the associated link without touching the wired lease.
        sta.phase=STA_DHCP;
        lease_begin(&sta.ip,sta.ip.xid+1,1);
        sta_dhcp();
    }else sta_dhcp();
}
static int sta_kde(const UINT8 *p,unsigned n){
    // Compare the authenticated RSN IE against the selected beacon before
    // accepting the group key. Reject a changed cipher or authenticator.
    int rsn=0,got=0;
    for(unsigned i=0;i+2<=n;){
        unsigned id=p[i],l=p[i+1];i+=2;
        if(id==221&&!l)break;
        if(l>n-i)return 0;
        if(id==48){
            if(rsn||l+2!=sta.ap.rsn_len||!eq(p+i-2,sta.ap.rsn,l+2))return 0;
            rsn=1;
        }
        if(id==221&&l==22&&get32(p+i)==0x000fac01){
            if(got||!(p[i+4]&3))return 0;
            sta.group_id=p[i+4]&3;cp(sta.keys.gtk,p+i+6,16);got=1;
        }
        i+=l;
    }
    return rsn&&got;
}
static int sta_key_reply(const UINT8 *in,int second){
    UINT8 frame[8+99+sizeof sta_rsn]={0};
    cp(frame,snap,6);put16(frame+6,0x888e);
    UINT8 *m=frame+8;
    unsigned n=second?sizeof sta_rsn:0;
    m[0]=in[0];m[1]=3;put16(m+2,95+n);m[4]=2;
    put16(m+5,second?0x10a:0x30a);
    cp(m+9,in+9,8);
    if(second){
        cp(m+17,sta.keys.snonce,32);put16(m+97,n);cp(m+99,sta_rsn,n);
    }
    return wifi_mic(sta.keys.ptk,m,99+n,0)&&sta_tx(0x108,sta.ap.ap,frame,107+n);
}
static void sta_eapol(UINT8 *m,unsigned size){
    if(size<99||m[0]<1||m[0]>3||m[1]!=3||m[4]!=2||be16(m+7)!=16)return;
    unsigned n=be16(m+97),flags=be16(m+5);
    if(n>512||size<99+n||be16(m+2)!=95+n)return;
    sta.eapol++;
    UINT64 replay=((UINT64)get32(m+9)<<32)|get32(m+13);
    if(flags==0x8a&&sta.phase==STA_KEYS){
        if(!sta.keyed){sta_stop("WPA2 requested / password needed");return;}
        if(sta.step&&replay<=sta.replay)return;
        if(!sta.step){
            UINT64 seed[4];
            if(!new_seed(seed)){sta_stop("No radio entropy");return;}
            cp(sta.keys.snonce,(UINT8 *)seed,32);sta_clear(seed,sizeof seed);
            cp(sta.keys.anonce,m+17,32);
            wifi_ptk(sta.keys.pmk,sta.local,sta.ap.ap,sta.keys.snonce,sta.keys.anonce,sta.keys.ptk);
            sta_clear(sta.keys.pmk,32);
        }else if(!eq(sta.keys.anonce,m+17,32))return;
        sta.replay=replay;sta.step=2;wifi.status="WPA2 / waiting for router";
        if(!sta_key_reply(m,1))sta_stop("WPA2 / reply failed");
        return;
    }
    if(flags!=0x13ca||!sta.step||replay<sta.replay||!eq(m+17,sta.keys.anonce,32))return;
    if(!wifi_mic(sta.keys.ptk,m,n+99,1)){sta_stop("WPA2 / router MIC invalid");return;}
    if(sta.step==4){
        // A retransmission can be acknowledged, never reinstall keys or reset PN.
        sta.replay=replay;sta_key_reply(m,0);return;
    }
    if(replay<=sta.replay||sta.phase!=STA_KEYS)return;
    UINT8 data[512];
    int ok=wifi_unwrap(sta.keys.ptk+16,m+99,n,data)&&sta_kde(data,n-8);
    sta_clear(data,sizeof data);
    if(!ok){sta_stop("WPA2 / invalid key data");return;}
    sta.replay=replay;sta.step=4;
    for(unsigned i=0;i<6;i++)sta.rpn[1][16]|=(UINT64)m[65+i]<<(8*i);
    if(!sta_key_reply(m,0)){sta_stop("WPA2 / confirmation failed");return;}
    sta.phase=STA_DHCP;lease_begin(&sta.ip,sta.ip.xid,1);sta_dhcp();
}
static void sta_input(UINT8 *ether,unsigned n){
    if(sta.phase==STA_DHCP){
        if(!lease_reply(ether,n,sta.local,&sta.ip))return;
        if(sta.ip.phase==NET_ACK){sta_dhcp();return;}
        if(sta.ip.addr==wired.addr){sta_stop("Wi-Fi / conflicting address");return;}
        sta.expiry=ticks();sta.phase=STA_UP;wifi.status="Wi-Fi connected / WPA2";
    }else{
        unsigned bytes=lease_respond(ether,n,sta.local,sta.ip.addr);
        if(bytes&&radio->send(ether,bytes)){
            if(be16(ether+12)==0x806)sta.arp++;else sta.ping++;
        }
    }
}

static void sta_data(const UINT8 *f,unsigned len){
    unsigned h=f[0]==8?24:26;
    if(len<h+8||(f[1]&0x84)||(f[22]&15)||(h==26&&(f[24]&128)))return;
    UINT8 body[1528],ether[1514];
    unsigned size=len-h;
    if(size>sizeof body)return;
    cp(body,f+h,size);
    UINT8 *p=body;
    if(!(f[1]&64)){
        if(size>=107&&eq(p,snap,6)&&be16(p+6)==0x888e&&eq(f+4,sta.local,6)&&eq(f+16,sta.ap.ap,6))
            sta_eapol(p+8,size-8);
        return;
    }
    if(sta.phase<STA_DHCP||size<24)return;
    if(!sta_crypt(f,p,size-16,1)){sta.rejected++;return;}
    sta.rx_ok++;p+=8;size-=16;
    if(!eq(p,snap,6)||size>1508)return;
    cp(ether,f+4,6);cp(ether+6,f+16,6);cp(ether+12,p+6,size-6);
    unsigned n=size+6;
    sta_input(ether,n);
}
