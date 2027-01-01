// Infrastructure station only. The radio never selects an SSID on its own.
enum { STA_IDLE, STA_FIND, STA_AUTH, STA_ASSOC, STA_KEYS, STA_DHCP, STA_UP };
enum { STA_TXQ=5, STA_SLOTS=8 };
static struct {
    WlanEntry ap;
    char name[33];
    UINT8 local[6];
    unsigned phase,aid,sent,done,tx_result,received,reason,eapol,attempt;
    UINT64 deadline;
    unsigned keyed,step,group_id,rx_ok,tx_ok,arp,ping,rejected;
    IPv4Lease ip;
    UINT64 replay,pn,rpn[2][17],expiry;
    struct {
        UINT8 pmk[32],ptk[48],gtk[16],anonce[32],snonce[32];
    } keys;
} sta;
static const UINT8 sta_rsn[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
static int sta_suite(const UINT8 **pp,unsigned *remaining,unsigned suite){
    if(*remaining<2)return 0;
    unsigned count=u16le(*pp);*pp+=2;*remaining-=2;
    if(count>*remaining/4)return 0;
    int found=0;
    while(count--){
        if(get32(*pp)==suite)found=1;
        *pp+=4;*remaining-=4;
    }
    return found;
}
static int sta_supported(const UINT8 *p,unsigned n){
    if(n<6||!eq(p,sta_rsn+2,6))return 0;
    p+=6;n-=6;
    if(!sta_suite(&p,&n,0xfac04)||!sta_suite(&p,&n,0xfac02))return 0;
    return !n||(n>=2&&!(p[0]&0x40)); // no mandatory PMF
}
static void sta_clear(void *mem,UINTN n){
    volatile UINT8 *p=mem;
    while(n--)*p++=0;
}
static void sta_stop(const char *why){
    sta_clear(&sta.keys,sizeof sta.keys);
    sta.keyed=0;
    wifi.status=why;
    sta.phase=STA_IDLE;
    if(radio)radio->stop();
}
static int sta_context(unsigned aid){
    WlanEntry *a=&sta.ap;
    UINT32 c[37]={0,aid?2:1,5};
    cp((UINT8 *)(c+4),sta.local,6);cp((UINT8 *)(c+6),a->ap,6);
    c[8]=a->channel<=14?15:0;c[9]=21;
    c[11]=a->caps&32;c[12]=(a->caps&1024)?16:0;
    c[13]=aid?4:68;
    for(unsigned i=0;i<4;i++){c[15+2*i]=0x03ff000f;c[16+2*i]=3|(256<<i);}
    if(aid){
        unsigned dt=a->dtim_count*a->bi*1024,period=a->bi*a->dtim;
        UINT64 tsf=a->tsf+dt;
        c[25]=1;c[26]=a->stamp+dt;c[27]=tsf;c[28]=tsf>>32;
        c[29]=a->bi;c[30]=~0u/a->bi;c[31]=period;c[32]=~0u/period;
        c[33]=10;c[34]=aid;c[35]=a->stamp;
    }
    return iwl_runtime_cmd(0x28,c,sizeof c);
}
static UINT64 iwl_tx_limit(void){return channel_deadline(ticks(),ticks_ms(750));}
static void sta_tx_done(const UINT8 *p){
    // Legacy TX_RSP v3, one non-aggregated frame. The scheduler's SSN
    // after the 4-byte status is the first TFD still owned by the device.
    if(wifi.pkt_len<48||p[8]!=1||((wifi.seq>>8)&31)!=STA_TXQ)return;
    unsigned count=(p[48]-sta.done)&255;
    if(((wifi.seq-sta.done)&255)>=count)return;
    if(channel_retire_n(&iwl_tx,channel_ticket(&iwl_tx),count)){
        sta.done+=count;sta.tx_result=u16le(p+44);
        if(channel_live(&iwl_tx))channel_arm(&iwl_tx,iwl_tx_limit());
    }
}
// Each posted descriptor owns a page until its completion notification.
// First 20 bytes, remainder of command + 802.11 header, then frame body.
static int sta_tx(unsigned type,const UINT8 *dest,const UINT8 *body,unsigned len){
    if(!wifi.owned||!len||len>2000||!channel_live(&iwl_rx)||
       channel_pending(&iwl_tx)>=STA_SLOTS||!iwl_radio_on())return 0;
    if(!channel_enqueue(&iwl_tx))return 0;
    if(channel_pending(&iwl_tx)==1){
        channel_arm(&iwl_tx,iwl_tx_limit());
        if(tick_before(iwl_tx.end,wifi.next))wifi.next=iwl_tx.end;
    }
    unsigned idx=sta.sent&255,slot=idx%STA_SLOTS;
    UINT8 *cmd=wifi.dma+4096*(IWL_FRAMES+slot);
    UINT16 *bc=(void *)(wifi.dma+4096*IWL_BC+1024*STA_TXQ);
    zero(cmd,84);
    cmd[0]=0x1c;cmd[2]=idx;cmd[3]=STA_TXQ;
    UINT32 *tx=(void *)(cmd+4);
    tx[0]=24+len;tx[1]=0x3008;
    tx[3]=0x4000|(sta.ap.channel<=14?0x20a:0x0d);
    tx[10]=~0u;tx[11]=(UINTN)(cmd+12);
    cmd[53]=7;cmd[54]=7;cmd[55]=(type&8)?0:8;cmd[56]=(type&8)?0:3;
    cmd[60]=type;cmd[61]=type>>8;cp(cmd+64,sta.ap.ap,6);
    cp(cmd+70,sta.local,6);cp(cmd+76,dest,6);cp(cmd+84,body,len);
    iwl_tfd(STA_TXQ,idx,cmd,84,len);
    bc[idx]=(len+24+8+3)/4;
    if(idx<64)bc[256+idx]=bc[idx];
    sta.sent++;dma_publish32(&IW(0x460),(STA_TXQ<<8)|(sta.sent&255));return 1;
}
static void sta_exchange(void){
    WlanEntry *a=&sta.ap;
    sta.attempt++;sta.deadline=channel_deadline(ticks(),ticks_ms(500));
    if(sta.phase==STA_AUTH){
        wifi.status="Authenticating station";
        const UINT8 auth[6]={0,0,1};
        sta_tx(0xb0,a->ap,auth,6);
    }else{
        wifi.status="Associating station";
        UINT8 b[96]={0x11,0,10,0,0};
        b[0]|=a->caps&32;b[1]=(a->caps>>8)&4;
        unsigned n=0;while(n<32&&sta.name[n])n++;
        b[5]=n;cp(b+6,(UINT8 *)sta.name,n);n+=6;
        static const UINT8 rates2[]={1,8,130,132,139,150,12,18,24,36,50,4,48,72,96,108};
        static const UINT8 rates5[]={1,8,140,18,152,36,176,72,96,108};
        unsigned count=a->channel<=14?sizeof rates2:sizeof rates5;
        cp(b+n,a->channel<=14?rates2:rates5,count);n+=count;
        cp(b+n,sta_rsn,sizeof sta_rsn);
        sta_tx(0,a->ap,b,n+sizeof sta_rsn);
    }
}
static void sta_begin(void){
    WlanEntry *a=&sta.ap;
    if(!a->channel){sta_stop("Selected WPA2 network unavailable");return;}
    UINT32 phy[9]={0,1,0,0,(a->channel<<8)|(a->channel<=14),wifi.txant,
                  (wifi.rxant<<1)|0x1400};
    UINT32 binding[6]={0,1,0,~0u,~0u,0};
    UINT8 queue[12]={0,0,0,STA_TXQ,1,0,1,64};
    UINT8 link[48]={[2]=255,[3]=255,[27]=0x3c,[40]=1<<STA_TXQ};
    cp(link+8,a->ap,6);
    UINT32 event[9]={0,1,0,0,50,0,1,300,0x08030001};
    IW(0x460)=STA_TXQ<<8;
    if(!iwl_runtime_cmd(0x1d,queue,sizeof queue)){sta_stop("Station queue failed");return;}
    if(!iwl_runtime_cmd(8,phy,sizeof phy)){sta_stop("Station channel failed");return;}
    if(!sta_context(0)){sta_stop("Station context failed");return;}
    if(!iwl_runtime_cmd(0x2b,binding,sizeof binding)){sta_stop("Station binding failed");return;}
    if(!iwl_runtime_cmd(0x18,link,sizeof link)||wifi.pkt_len<8||(wifi.response[0]!=1)){
        sta_stop("Station setup failed");return;
    }
    if(!iwl_runtime_cmd(0x29,event,sizeof event)){sta_stop("Station time event failed");return;}
    sta.phase=STA_AUTH;sta_exchange();
}
#include "wpa.h"
static void sta_frame(const UINT8 *f,unsigned len){
    if(len<24||!eq(f+10,sta.ap.ap,6)||(!eq(f+4,sta.local,6)&&!(f[4]&1)))return;
    if((f[0]&12)==0&&(!eq(f+16,sta.ap.ap,6)||!eq(f+4,sta.local,6)))return;
    sta.received++;
    if((f[0]==0xa0||f[0]==0xc0)&&len>=26){
        sta.reason=u16le(f+24);sta_stop("Disconnected by network");return;
    }
    if(sta.phase==STA_AUTH&&f[0]==0xb0&&len>=30&&!u16le(f+24)&&u16le(f+26)==2){
        sta.reason=u16le(f+28);
        if(sta.reason){sta_stop("Station authentication declined");return;}
        sta.phase=STA_ASSOC;sta.attempt=0;sta_exchange();return;
    }
    if(sta.phase==STA_ASSOC&&f[0]==0x10&&len>=30){
        sta.reason=u16le(f+26);sta.aid=u16le(f+28)&0x3fff;
        if(sta.reason||!sta.aid||sta.aid>2007){sta_stop("Association declined");return;}
        if(!sta_context(sta.aid)){sta_stop("Wi-Fi / association context failed");return;}
        if(!wifi.dynamic_quota){
            unsigned stride=wifi.quota_v2?4:3;
            UINT32 quota[16]={0,128};
            for(unsigned i=1;i<4;i++)quota[stride*i]=~0u;
            if(!iwl_runtime_cmd(0x2c,quota,stride*16)){sta_stop("Wi-Fi / quota failed");return;}
        }
        UINT8 multicast[12]={1,0,0,1};
        cp(multicast+4,sta.ap.ap,6);
        if(!iwl_runtime_cmd(0xd0,multicast,12)){sta_stop("Wi-Fi / group setup failed");return;}
        sta.phase=STA_KEYS;sta.deadline=channel_deadline(ticks(),hz*4);wifi.status="Waiting for WPA2";
        return;
    }
    if(sta.phase>=STA_KEYS&&(f[0]==8||f[0]==0x88)&&(f[1]&3)==2){
        sta_data(f,len);
    }
}
static int sta_select(const UINT8 *name,UINTN size,const UINT8 *pmk){
    if(!size||size>32||wifi.owned||wifi.dma||radio_busy()||io_busy(&wifi))return 0;
    for(unsigned i=0;i<size;i++)if(name[i]<32||name[i]>126)return 0;
    UINT64 seed[4];if(!new_seed(seed))return 0;
    zero((UINT8 *)&sta,sizeof sta);
    cp(sta.local,(UINT8 *)seed,6);sta.local[0]=(sta.local[0]&252)|2;
    sta.ip.xid=seed[1];sta_clear(seed,sizeof seed);
    if(pmk){cp(sta.keys.pmk,pmk,32);sta.keyed=1;}
    cp((UINT8 *)sta.name,name,size);sta.phase=STA_FIND;
    iwl_load(WIFI_SCAN);
    if(!wifi.scanning)sta_stop(wifi.status);
    return wifi.scanning;
}
