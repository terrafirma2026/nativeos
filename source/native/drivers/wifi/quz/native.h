// QuZ/JF1 API 77. Check the radio and subsystem, not the computer model.
extern UINTN quz_size(void);
extern const char *quz_start(volatile UINT8 *,UINT8 *,const UINT8 *,const UINT8 *,UINTN,const UINT8 *);
EngineChannel quz_channels[Q_COUNT];
extern const char *quz_dispatch(UINT8 *,int,UINT64);
extern int quz_rx_drained(UINT32 *);
extern int quz_close(void);
static struct {
    UINT16 command;
    UINT64 deadline;
    int kick;
} quz;
#include "probe.h"
unsigned quz_command(void){return pci_read(radio_device->key,4);}
int quz_bus(int enable){
    if(pci_read(radio_device->key,0)!=radio_device->id)return 0;
    UINT16 value=quz.command|0x402|(enable?4:0);
    pci_write16(radio_device->key,4,value);
    return (UINT16)quz_command()==value;
}
UINT64 quz_due(unsigned ms){return channel_deadline(ticks(),ticks_ms(ms));}
void quz_kick(void){quz.kick=1;wifi.next=ticks();}
void quz_settle(unsigned us){
    io_settle(&wifi,ticks_us(us));
}
int quz_route(void){
    if(!io_park||radio_cancel||power_pending||wifi.irq)return 0;
    wifi.seen=wifi_irqs;
    wifi.irq=irq_prepare(radio_device,VECTOR_WIFI,2,&radio_pin,&wifi_irqs,
                         (volatile UINT32 *)(wifi.regs+8),(volatile UINT32 *)(wifi.regs+12));
    return wifi.irq;
}
int quz_enable_irq(void){
    return irq_arm(radio_device,&wifi.irq,2,&radio_pin);
}
static int quz_step(void *ctx,Engine *e){
    if(power_pending||radio_cancel)return IO_FAILED;
    UINT64 seq=wifi_irqs;
    if(wifi.seen!=seq){wifi.seen=seq;return IO_DONE;}
    if(!tick_before(e->now,*(UINT64 *)ctx)||!tick_before(e->now,quz.deadline))return IO_TIMEOUT;
    engine_due(e,*(UINT64 *)ctx);
    engine_due(e,quz.deadline);
    return IO_PENDING;
}
int quz_continue(UINT64 end){
    if(io_checkpoint)io_checkpoint(&wifi);
    UINT64 now=ticks();
    return !power_pending&&!radio_cancel&&tick_before(now,end)&&tick_before(now,quz.deadline);
}
int quz_event(UINT64 end){
    return io_await(quz_step,&end,&wifi);
}
int quz_seed(UINT8 *p){
    UINT64 seed[4];
    if(!new_seed(seed))return 0;
    cp(p,(UINT8 *)seed,32);sta_clear(seed,sizeof seed);
    return 1;
}
void quz_found(const UINT8 *name,unsigned n,unsigned channel,int privacy,int personal){
    if(!n||n>32||wlan.count>=WLAN_LIMIT)return;
    for(unsigned i=0;i<n;i++)if(name[i]<32||name[i]>126)return;
    WlanEntry *a=wlan.list+wlan.count++;
    cp((UINT8 *)a->name,name,n);a->channel=channel;a->privacy=privacy;a->rsn_len=personal;
}
extern int quz_queue(const UINT8 *,unsigned);
extern const UINT8 *quz_local(void);
static struct {UINT8 ssid[32],pmk[32];unsigned n,start;} request_quz;
static UINT64 quz_silence;
static UINT32 quz_cutoff;
static int quz_rejoining,quz_activity;
extern const char quz_missing[],quz_no_ack[];
static unsigned quz_retry_ms;
// Only a matching beacon arms the watch. Validated data keeps it alive.
void quz_beacon(void){quz_activity=1;}
static int quz_silent(UINT64 now){
    if(quz_activity){
        quz_activity=0;
        quz_cutoff=0;
        quz_silence=channel_deadline(now,ticks_ms(5000));
    }
    return quz_silence&&!tick_before(now,quz_silence)&&quz_rx_drained(&quz_cutoff);
}
static int quz_receiving;
void quz_input(UINT8 *frame,unsigned n){
    if(sta.phase<STA_DHCP)return;
    if(quz_silence)quz_activity=1;
    sta_input(frame,n);
}
static void quz_stop(void){
    wifi.scanning=0;
    quz_activity=0;
    quz_silence=0;
    quz_cutoff=0;
    quz_retry_ms=0;
    if(!quz_rejoining)sta_clear(&request_quz,sizeof request_quz);
    if(quz_receiving||!wifi.owned)return;
    wifi.owned=0;
    quz.kick=0;
    int idle=quz_close();
    if(!radio_irq_stop())idle=0;
    if(pci_read(radio_device->key,0)==radio_device->id){
        pci_write16(radio_device->key,4,quz.command);
        if((UINT16)quz_command()!=quz.command)idle=0;
    }else idle=0;
    if(!idle){
        wifi.status="QuZ DMA stop unconfirmed. Reboot required";return;
    }
    sta_clear(wifi.dma,quz_size());
    if(radio_release())quz_idle_channels();
}
static UINT8 *quz_firmware;
static int quz_valid(UINT8 *image,UINTN n){
    static const UINT8 digest[32]={
        0x9b,0xce,0xf1,0x3f,0x87,0x8c,0x4d,0x33,0x10,0x28,0x1f,0xb1,0x55,0xc4,0x09,0xa8,
        0xc0,0xae,0x23,0x6a,0x68,0x9f,0xa7,0xc7,0x81,0x0b,0xce,0x22,0x5c,0x88,0x65,0x0d};
    return image&&n==QUZ_BYTES&&firmware_sha256(image,n,digest);
}
extern int ws_idle(void),ws_stat(const char *,unsigned,unsigned *),ws_close(unsigned);
extern int ws_open(const char *,unsigned,unsigned *);
extern int ws_io(unsigned,int,uint64_t,uint8_t *,unsigned,unsigned *);
static UINT8 *quz_buffers(const Device *dev){
    return dma_alloc32(dev->key,quz_size()/4096,1);
}
static int quz_run(void){
    static const char path[]="/workspace/firmware/iwlwifi-QuZ-a0-jf-b0-77.ucode";
    enum {size=QUZ_BYTES};
    if(wifi.dma)return 0;
    if(!quz_firmware&&!ws_idle()){wifi.status="Storage busy";return 0;}
    unsigned h,a[3],count=0;
    UINT8 *image=quz_firmware;
    int ok=1;
    if(image)count=size;
    else{
        if(ws_open(path,1,&h)){wifi.status="QuZ firmware missing";return 0;}
        image=(void *)(UINTN)pages_get((size+4095)/4096,0);
        ok=image&&!ws_stat(NULL,h,a)&&!a[2]&&a[0]==size&&
            !ws_io(h,0,0,image,size,&count)&&count==size;
        if(ws_close(h))ok=0;
    }
    if(!ok||!quz_valid(image,count))wifi.status="Invalid QuZ firmware";
    else if(!request_quz.start)wifi.status="QuZ firmware verified";
    else if(!clock_ready)wifi.status="QuZ timer unavailable";
    else if((quz_command()&7)!=2||mm32(wifi.regs,12))wifi.status="QuZ controller busy";
    else if(!(mm32(wifi.regs,0x24)&0x08000000))wifi.status="QuZ radio disabled";
    else{
        quz.command=quz_command();
        wifi.dma=quz_buffers(radio_device);
        wifi.owned=wifi.dma!=NULL;
        if(!wifi.dma)wifi.status="QuZ DMA unavailable";
        else if(!quz_bus(0))wifi.status="QuZ bus unavailable";
        else{
            zero((UINT8 *)&wlan,sizeof wlan);
            quz.deadline=quz_due(45000);
            wifi.status=quz_start(wifi.regs,wifi.dma,image,request_quz.ssid,request_quz.n,request_quz.pmk);
            const UINT8 *mac=quz_local();
            if(mac&&!radio_cancel&&!power_pending){
                cp(sta.local,mac,6);
                sta.phase=STA_DHCP;
                lease_begin(&sta.ip,(UINT32)ticks(),1);
                wifi.scanning=1;wifi.next=ticks();
            }
        }
    }
    if(image&&image!=quz_firmware)pages_put((UINTN)image);
    return wifi.scanning;
}
static void quz_task(void){
    if(!quz_run())sta_stop(radio_cancel?"Disconnected":wifi.status);
    // Keep only the active session's join request until stop or cancellation.
    radio_cancel=0;
}
static int quz_submit(int start,const UINT8 *name,unsigned n,const UINT8 *pmk){
    if(quz_retry_ms||wifi.dma||io_busy(&wifi)||radio_busy())return 0;
    request_quz.start=start;
    if(n){
        cp(request_quz.ssid,name,n);request_quz.n=n;
        cp(request_quz.pmk,pmk,32);
    }
    if(task_start(&radio_task,&wifi,quz_task)){
        wifi.status="Reading firmware";return 1;
    }
    sta_clear(&request_quz,sizeof request_quz);
    wifi.status="Radio task unavailable";return 0;
}
static int quz_join(const UINT8 *name,UINTN n,const UINT8 *pmk){
    return name&&pmk&&n&&n<=32&&quz_submit(WIFI_SCAN,name,n,pmk);
}
static void quz_load(int start){quz_submit(start,NULL,0,NULL);}
static int quz_can_retry(void){
    return request_quz.n&&!radio_cancel&&!power_pending&&!radio_closing;
}
// No hardware is owned while waiting. A disconnect cancels the timer via quz_stop.
static void quz_schedule_retry(unsigned previous){
    quz_retry_ms=!previous?2000:previous>=16000?30000:previous*2;
    wifi.status="QuZ waiting for network";
    wifi.seen=wifi_irqs;
    wifi.next=quz_due(quz_retry_ms);
    wifi.scanning=1;
}
static void quz_recover(unsigned previous){
    wifi.scanning=0;
    quz_retry_ms=0;
    if(quz_can_retry()&&!wifi.dma&&quz_run())return;
    quz_rejoining=quz_can_retry()&&wifi.status==quz_missing;
    sta_stop(radio_cancel?"Disconnected":wifi.status);
    if(quz_rejoining&&!wifi.dma&&quz_can_retry())quz_schedule_retry(previous);
    else sta_clear(&request_quz,sizeof request_quz);
    quz_rejoining=0;
    radio_cancel=0;
}
static void quz_service(void){
    if(!wifi.scanning)return;
    if(quz_retry_ms){
        wifi.seen=wifi_irqs;
        if(!tick_before(ticks(),wifi.next))quz_recover(quz_retry_ms);
        return;
    }
    UINT64 seq=wifi_irqs;
    int irq=seq!=wifi.seen;
    wifi.seen=seq;
    quz.kick=0;
    quz_receiving=1;
    UINT64 now=ticks();
    const char *error=quz_dispatch(wifi.dma,irq,now);
    quz_receiving=0;
    if(!wifi.scanning){quz_stop();return;}
    if(sta.phase==STA_UP&&quz_can_retry()&&(error==quz_no_ack||(!error&&quz_silent(now)))){
        quz_rejoining=1;
        sta_stop("QuZ reconnecting");
        quz_rejoining=0;
        // Never reuse a quarantined ring or restart after an explicit disconnect.
        if(!wifi.dma&&quz_can_retry())quz_recover(0);
        else sta_clear(&request_quz,sizeof request_quz);
        return;
    }
    if(error||radio_cancel){sta_stop(error?error:"Disconnected");radio_cancel=0;return;}
    sta_tick();
    if(!wifi.scanning)return;
    now=ticks();
    wifi.next=quz.kick?now:station_wake(now,quz_channels+Q_TX);
    if(sta.phase==STA_UP&&quz_silence&&tick_before(quz_silence,wifi.next))
        wifi.next=quz_silence;
}
