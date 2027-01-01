// API 36, UMAC v7 passive scan. Respect both NVM and the current
// firmware channel profile. No directed probes during discovery.
static unsigned iwl_channel(unsigned i){
    return i<14?i+1:i<42?36+4*(i-14):149+4*(i-42);
}
static void iwl_scan_start(void){
    UINT32 q=0;
    wifi.status="Scan / DQA setup";
    if(!iwl_runtime_cmd(0x500,&q,sizeof q))return;
    IW(0x460)=1u<<8;
    UINT8 queue[12]={0,1,8,1,1,0,5,64};
    wifi.status="Scan / auxiliary queue";
    if(!iwl_runtime_cmd(0x1d,queue,sizeof queue))return;
    UINT8 station[48]={[2]=255,[3]=255,[4]=4,[16]=1,[35]=4,[40]=2};
    wifi.status="Scan / auxiliary station";
    if(!iwl_runtime_cmd(0x18,station,sizeof station)||wifi.pkt_len<8||
       (iwl_le(wifi.response)&255)!=1)return;
    // GET_CURRENT, without a country override. Unknown or empty profiles
    // stop before any scan. This part uses the v3 response layout.
    UINT8 mcc[28]={'Z','Z',16};
    wifi.status="Scan / regulatory profile";
    if(!iwl_runtime_cmd(0xc8,mcc,sizeof mcc)||wifi.pkt_len<20)return;
    const UINT8 *profile=wifi.response;
    unsigned count=iwl_le(profile+12);
    wifi.profile=iwl_le(profile);
    if(wifi.profile>1||!count||count>(wifi.pkt_len-20)/4)return;
    // Intel 8265-36 declares 52 slots, 51 mapped NVM channel entries.
    enum { CAP=52, TAIL=48+CAP*8, SIZE=TAIL+12+528+20*34 };
    UINT8 cfg[36+CAP]={0};
    unsigned n=0;
    for(unsigned i=0;i<count&&i<51;i++)
        if((wifi.permitted&(1ULL<<i))&&(iwl_le(profile+16+4*i)&1))
            cfg[36+n++]=iwl_channel(i);
    if(!n)return;
    wifi.scan_channels=n;
    UINT32 setup[4]={0x2ef01u|(n<<26),wifi.txant,wifi.rxant,0x0fff0fff};
    cp(cfg,(UINT8 *)setup,sizeof setup);
    cfg[24]=10;cfg[25]=110;cfg[26]=44;cfg[27]=90;
    // Locally administered listen-only scan identity. No probe template.
    cfg[28]=2;cfg[33]=1;cfg[34]=1;
    if(sta.phase==STA_FIND)cp(cfg+28,sta.local,6);
    wifi.status="Scan / channel setup";
    if(!iwl_runtime_cmd(0x10c,cfg,sizeof cfg))return;
    UINT8 request[SIZE]={0};
    request[8]=2; // high priority
    request[12]=0x2c;request[13]=0x20; // passive, pass all, report iteration, adaptive dwell
    request[16]=10;request[17]=110;request[18]=44;
    request[19]=2;request[20]=10;request[22]=44;request[23]=1;
    request[40]=2;request[45]=n;
    for(unsigned i=0;i<n;i++){
        request[48+i*8+4]=cfg[36+i];request[48+i*8+5]=1;
    }
    request[TAIL+2]=1;
    wifi.status="Scan request failed";
    if(!iwl_runtime_cmd(0x10d,request,sizeof request))return;
    zero((UINT8 *)&wlan,sizeof wlan);
    wifi.scanning=1;wifi.next=ticks();wifi.scan_end=channel_deadline(wifi.next,hz*10);
    wifi.status="Listening for networks";
}
static void iwl_beacon(const UINT8 *p,unsigned n){
    if(n<44)return;
    unsigned len=u16le(p);
    if(len<36||len>n-8||(iwl_le(p+4+len)&3)!=3)return;
    const UINT8 *f=p+4;
    if(f[0]!=0x80&&f[0]!=0x50)return;
    WlanEntry a={0};
    a.caps=u16le(f+34);a.privacy=(a.caps>>4)&1;
    a.channel=wifi.rx_channel;cp(a.ap,f+16,6);
    a.bi=u16le(f+32);a.stamp=wifi.stamp;a.dtim=1;
    cp((UINT8 *)&a.tsf,f+24,8);
    for(unsigned i=36;i+2<=len;){
        unsigned id=f[i],size=f[i+1];i+=2;
        if(size>len-i)return;
        if(id==0){
            if(!size||size>32||a.name[0])return;
            for(unsigned k=0;k<size;k++)if(f[i+k]<32||f[i+k]>126)return;
            cp((UINT8 *)a.name,f+i,size);
        }else if(id==48&&size+2<=sizeof a.rsn&&sta_supported(f+i,size)){
            a.rsn_len=size+2;cp(a.rsn,f+i-2,size+2);
        }else if(id==5&&size>=2&&f[i+1]){
            a.dtim_count=f[i];a.dtim=f[i+1];
        }else if(id==3&&size==1&&f[i]!=a.channel)return;
        i+=size;
    }
    if(!a.name[0])return;
    int target=sta.phase==STA_FIND&&eq((UINT8 *)a.name,(UINT8 *)sta.name,33);
    if(target&&a.privacy&&a.rsn_len&&a.bi&&(a.caps&3)==1&&!(a.ap[0]&1)&&
        eq(a.ap,f+10,6)&&(!sta.ap.channel||(sta.ap.channel<=14&&a.channel>14)))sta.ap=a;
    for(unsigned j=0;j<wlan.count;j++){
        WlanEntry *b=wlan.list+j;
        if(b->privacy==a.privacy&&eq((UINT8 *)b->name,(UINT8 *)a.name,33)){
            if(a.rsn_len)*b=a;
            if(target)wlan.selected=j;
            return;
        }
    }
    if(wlan.count<WLAN_LIMIT){
        if(target)wlan.selected=wlan.count;
        wlan.list[wlan.count++]=a;
    }
}
// Both radios wake on MSI, a pending TX watchdog or a station deadline.
static UINT64 station_wake(UINT64 now,const EngineChannel *tx){
    Engine e={now,INT64_MAX};
    channel_due(tx,&e);
    if(sta.phase==STA_UP){
        UINT64 seconds=sta.ip.lease;
        if(seconds>INT64_MAX/hz)seconds=INT64_MAX/hz;
        engine_due(&e,channel_deadline(sta.expiry,seconds*hz));
    }else if(sta.phase==STA_DHCP)engine_due(&e,sta.ip.deadline);
    else engine_due(&e,sta.phase>=STA_AUTH?sta.deadline:wifi.scan_end);
    return now+e.delay;
}
static UINT64 wifi_delay(UINT64 now,UINT64 delay){
    if(!wifi.scanning)return delay;
    if(wifi.deferred||wifi.seen!=wifi_irqs||!tick_before(now,wifi.next))return 0;
    return wifi.next-now<delay?wifi.next-now:delay;
}
// A service turn may collect beacons and TX acknowledgements while a file
// is pending. A station transition can start a command. Preserve its RX
// page until the foreground has consumed it, before asking for another.
static inline const UINT8 *wifi_take(int control){
    const UINT8 *p=wifi.deferred?wifi.deferred:iwl_next(0);
    if(!p)return NULL;
    if(!control&&(sta.phase>=STA_AUTH?wifi.last==0xc1:(wifi.last&255)==15)){
        wifi.deferred=p;
        return NULL;
    }
    wifi.deferred=NULL;
    return p;
}
static void wifi_drain(UINT64 now,int control){
    if(!wifi.scanning||wifi_delay(now,1))return;
    wifi.seen=wifi_irqs;wifi.next=now;
    unsigned budget=32;
    while(budget){
        const UINT8 *p=wifi_take(control);
        if(!p)break;
        unsigned n=wifi.pkt_len-4;
        budget--;
        if(wifi.last==0xc0&&n>=24){wifi.rx_channel=u16le(p+30);wifi.stamp=iwl_le(p+12);}
        if(sta.phase>=STA_AUTH){
            if(wifi.last==0xc1&&n>=32){
                unsigned len=u16le(p+8);
                if(len<=n-8&&(iwl_le(p+12+len)&3)==3)sta_frame(p+12,len);
                if(!wifi.scanning)return;
            }
            continue;
        }
        if(wifi.last==0xc1){wifi.scan_frames++;iwl_beacon(p+8,n);}
        if((wifi.last&255)==15&&n>=8){
            wifi.scan_status=p[14];
            if(wifi.scan_status==1&&sta.phase==STA_FIND){sta_begin();return;}
            sta_stop(wifi.scan_status==1?"Scan complete":"Scan stopped");return;
        }
    }
    if(!budget||wifi.deferred)return;
    if(control){
        now=ticks();
        if((wifi.csr&0x22000000)||!channel_live(&iwl_rx))sta_stop("Radio / device error");
        else if(!iwl_radio_on())sta_stop("Radio unavailable");
        else if(channel_expired(&iwl_tx,now))sta_stop("Wi-Fi / TX timeout");
        else if(sta.phase>=STA_DHCP)sta_tick();
        else if(sta.phase>=STA_AUTH){
            if(!tick_before(now,sta.deadline)){
                if(sta.phase<STA_KEYS&&sta.attempt<3)sta_exchange();
                else sta_stop(sta.phase==STA_AUTH?"Authentication timeout":
                              sta.phase==STA_ASSOC?"Association timeout":"WPA2 timeout");
            }
        }else if(!tick_before(now,wifi.scan_end))sta_stop("Scan timed out");
    }
    if(wifi.scanning)wifi.next=station_wake(now,&iwl_tx);
}
static void wifi_service(void){
    if(wifi.scanning)wifi_drain(ticks(),1);
}
