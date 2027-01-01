#include <assert.h>
#include <stdio.h>
#include "native.c"

static unsigned turns,discoveries,paint,timers_due,ethernet;
static int progress(void *ctx,Engine *e){
    unsigned *n=ctx;
    (*n)++;
    return *n==100?IO_DONE:IO_PENDING;
}
static int parked(IoRequest *wait){
    assert(wait->cap==INT64_MAX);
    Engine e={*(UINT64 *)wait->ctx-1,wait->cap};
    assert(io_resume(wait,&e)==IO_PENDING&&e.delay==1);
    io_advance(&e);
    wifi_irqs++;
    turns++;
    return io_resume(wait,&e);
}
static int transmit(const UINT8 *frame,unsigned n){
    if(n==42)return be16(frame+20)==2;
    assert(n==342&&frame[12]==8&&frame[13]==0);
    discoveries++;
    return 1;
}

static int stopped,probes;
static int match(Device *d){probes++;return d->key==2;}
static void shutdown_radio(void){stopped++;wifi.scanning=0;}
static void pending_scan(void){assert(0);}
int quz_close(void){assert(0);return 0;}
UINTN quz_size(void){assert(0);return 0;}
static int rx_pending;
int quz_rx_drained(UINT32 *cutoff){
    if(!*cutoff)*cutoff=9;
    return !rx_pending;
}
static void quz_arp(void){
    UINT8 arp[42]={[6]=2,[12]=8,6,0,1,8,0,6,4,0,1,2};
    put32(arp+38,sta.ip.addr);
    quz_input(arp,sizeof arp);
    assert(be16(arp+20)==2);
}
static void quz_session(void){
    // No hardware owned here. Only a loss-triggered stop can retain the join.
    request_quz.n=4;
    request_quz.pmk[31]=1;
    // Valid ARP traffic can arrive in the same batch as the silence deadline.
    sta.phase=STA_UP;sta.ip.addr=0xc0000201;
    UINT64 now=ticks(),gap=ticks_ms(5000);
    quz_arp();
    assert(!quz_silent(now)&&!quz_silence);
    quz_beacon();
    assert(!quz_silent(now)&&quz_silence==now+gap);
    quz_arp();
    assert(sta.arp==2&&!quz_silent(now+gap));
    rx_pending=1;
    assert(!quz_silent(now+2*gap-1)&&!quz_cutoff);
    assert(!quz_silent(now+2*gap)&&quz_cutoff==9);
    rx_pending=0;
    quz_beacon();
    assert(!quz_silent(now+2*gap+1)&&!quz_cutoff);
    assert(quz_silent(now+3*gap+1));
    quz_beacon();
    sta.phase=STA_IDLE;
    quz_rejoining=1;
    quz_stop();
    assert(!quz_silent(now)&&!quz_silence&&!quz_cutoff&&request_quz.n==4&&request_quz.pmk[31]);
    unsigned delay=0;
    for(unsigned i=0;i<64;i++){
        UINT64 start=ticks();
        quz_schedule_retry(delay);
        delay=i<4?2000u<<i:30000u;
        assert(quz_retry_ms==delay&&wifi.scanning&&!wifi.dma);
        assert(!tick_before(wifi.next,channel_deadline(start,ticks_ms(delay))));
        assert(quz_can_retry());
    }
    radio_cancel=1;assert(!quz_can_retry());radio_cancel=0;
    radio_closing=1;assert(!quz_can_retry());radio_closing=0;
    quz_rejoining=0;
    quz_stop();
    assert(!request_quz.n&&!request_quz.pmk[31]&&!quz_retry_ms&&!wifi.scanning&&!quz_can_retry());
}
int main(void){
    Device a={.id=0xa0f08086,.key=1,.class_rev=0x02800020};
    Device b=a;b.key=2;
    const RadioDriver mock={.id=a.id,.probe=match,.stop=shutdown_radio,.send=transmit};
    assert(!radio_bind(&mock,&a)&&!radio_device&&!radio&&module_pci_free(&a));
    assert(radio_bind(&mock,&b)&&!module_pci_free(&b));
    assert(!radio_bind(&mock,&a)&&probes==2&&module_pci_free(&a));
    Device alias=b;assert(!module_pci_free(&alias)&&module_pci_free(&a));
    hz=1000000000;
    quz_session();
    for(unsigned cable=0;cable<2;cable++){
        wired.addr=cable?0xc0000201:0;
        IPv4Lease previous=wired;
        sta.phase=STA_UP;sta.ip.lease=10;sta.expiry=ticks()-11*hz;
        sta_tick();
        assert(sta.phase==STA_DHCP&&discoveries==cable+1);
        assert(!__builtin_memcmp(&wired,&previous,sizeof wired));
    }
    wifi.scanning=1;radio_task.run=pending_scan;
    IoWork jobs[3]={0};
    assert(io_submit(jobs,progress,&paint,&paint));
    assert(io_submit(jobs+1,progress,&timers_due,&timers_due));
    assert(io_submit(jobs+2,progress,&ethernet,&ethernet));
    io_park=parked;quz.deadline=ticks()+hz;
    for(int i=0;i<100;i++)assert(quz_event(ticks()+hz/2)==IO_DONE);
    assert(paint==100&&timers_due==100&&ethernet==100&&!io_work);
    quz.deadline=ticks()-1;
    assert(quz_event(ticks()+hz)==IO_TIMEOUT&&turns==100);
    UINT64 now=ticks(),until=now+hz;
    quz.deadline=until;
    assert(io_submit(jobs,quz_step,&until,&wifi));
    io_advance(&(Engine){now,hz});
    assert(io_slots[WAKE_WIFI]==jobs&&!io_work);
    radio_disconnect();
    io_advance(&(Engine){now+1,hz});
    assert(jobs->result==IO_FAILED&&!io_slots[WAKE_WIFI]&&!io_live());
    assert(radio_cancel&&quz_event(ticks()+hz)==IO_FAILED&&turns==100&&!radio_idle(NULL)&&!stopped);
    radio_task.run=NULL;
    radio_disconnect();
    assert(!radio_cancel&&!wifi.scanning&&stopped==1);
    sta.phase=STA_UP;wifi.scanning=1;
    radio_stop();radio_stop();
    assert(stopped==2&&sta.phase==STA_IDLE&&!wifi.scanning&&radio_closing);
    puts("PASS QuZ IRQ dispatch with mock UI, timer and Ethernet owners, Wi-Fi lease with/without cable");
    puts("PASS PCI ownership, failed probe, second adapter, scan cancellation and idempotent shutdown");
}
