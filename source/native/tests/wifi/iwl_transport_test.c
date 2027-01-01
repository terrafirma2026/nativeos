// MMIO fixture for the 8265 startup protocol. No real PCI accesses.
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include "native.c"
static unsigned turns;
static void queued_scan(void){assert(0);}
static void stage_turn(void *owner){
    assert(owner==&wifi);
    assert(!*(volatile UINT32 *)(wifi.regs+0x1e20));
    turns++;
}
int main(void){
    static UINT32 csr[2048];
    static UINT8 dma[4096*IWL_DMA_PAGES] __attribute__((aligned(4096)));
    static UINT8 bytes[IWL_TRANSFER];
    hz=1000000000;
    // A quiet link has no periodic wake. IRQs and earlier deadlines win.
    UINT64 now=UINT64_MAX-hz;
    assert(radio_window(now,hz)==hz);
    wifi.scanning=1;sta.phase=STA_UP;sta.expiry=now;sta.ip.lease=60;
    wifi.next=station_wake(now,&iwl_tx);
    assert(radio_window(now,90*hz)==60*hz);
    wifi_irqs++;assert(!radio_window(now,hz));
    radio_task.run=queued_scan;
    assert(radio_window(now,hz)==hz);
    radio_task.run=NULL;wifi.seen=wifi_irqs;
    assert(channel_begin(&iwl_tx,now+500));
    assert(station_wake(now,&iwl_tx)==now+500);
    channel_quiesce(&iwl_tx);
    sta.phase=STA_DHCP;sta.ip.deadline=now+300;
    assert(station_wake(now,&iwl_tx)==now+300);
    sta.phase=STA_AUTH;sta.deadline=now+200;
    assert(station_wake(now,&iwl_tx)==now+200);
    sta.phase=STA_FIND;wifi.scan_end=now+100;
    assert(station_wake(now,&iwl_tx)==now+100);
    wifi.scanning=0;sta.phase=STA_IDLE;wifi.next=0;
    // Parked startup is exclusive even before the first DMA allocation.
    assert(!radio_busy()&&radio_idle(NULL));
    io_lock(&radio_control);
    assert(radio_busy()&&!radio_idle(NULL));
    io_unlock(&radio_control);
    radio_task.run=queued_scan;
    assert(radio_busy()&&!radio_idle(NULL));
    radio_task.run=NULL;radio_closing=1;
    assert(radio_busy()&&radio_idle(NULL));
    radio_closing=0;
    wifi.regs=(void *)csr;
    wifi.dma=dma;
    io_checkpoint=stage_turn;
    memset(dma,0xa5,sizeof dma);
    iwl_stage(dma,NULL,sizeof dma);
    assert(turns==IWL_DMA_PAGES-1);
    for(unsigned i=0;i<sizeof dma;i++)assert(dma[i]==0);
    turns=0;
    bytes[4096]=bytes[4097]=1;
    iwl_stage(dma,bytes,4097);
    assert(turns==1&&dma[4096]==1&&!dma[4097]);
    turns=0;
    csr[0]=~0u;
    assert(!iwl_claim());
    csr[0]=0x80000;
    for(int i=0;i<2;i++){
        csr[0]&=~0x400000u;
        csr[0x88/4]=0;
        assert(iwl_claim()&&csr[0]==0x480000&&csr[0x88/4]==32);
    }
    csr[0x24/4]=0;
    assert(!iwl_radio_on()&&wifi.blocked);
    csr[0x24/4]=1u<<27;
    assert(iwl_radio_on()&&!wifi.blocked);
    csr[0x24/4]=~0u;
    assert(!iwl_radio_on());
    iwl_queues(0x1000000);
    assert(csr[0x197c/4]==(0x1000000+IWL_KW*4096)/16);
    for(unsigned i=0;i<31;i++){
        unsigned off=i<16?0x19d0+i*4:i<20?0x1bf0+4*(i-16):0x1b20+4*(i-20);
        assert(csr[off/4]==(0x1000000+IWL_TX*4096+i*32768)/256);
    }
    bytes[0]=12;bytes[IWL_TRANSFER-1]=37;
    assert(iwl_rx_start()&&!iwl_rx_start()&&channel_pending(&iwl_rx)==248);
    csr[8/4]=1u<<27;
    assert(iwl_transfer(0,bytes,IWL_TRANSFER));
    assert(turns==IWL_TRANSFER/4096-1);
    io_checkpoint=NULL;
    puts("PASS 8265 DMA clears and staging yield per page before device submission");
    assert(!memcmp(bytes,dma+4096,IWL_TRANSFER));
    assert(csr[0x194c/4]==IWL_TRANSFER&&wifi.loaded==IWL_TRANSFER);
    csr[0x450/4]=16;
    assert(iwl_transfer(0x40000,bytes,1024));
    assert(csr[0x44c/4]==16&&csr[0x19c8/4]==0x40000);
    csr[8/4]=1u<<29;
    assert(!iwl_transfer(0x40000,bytes,1024)&&csr[0x44c/4]==16);
    assert(wifi.loaded==IWL_TRANSFER+1024);
    // A late transfer interrupt cannot make the shared staging pages free.
    UINT32 failed=channel_ticket(&iwl_request);
    csr[8/4]=1u<<27;
    bytes[0]=23;
    assert(channel_draining(&iwl_request)&&!iwl_transfer(0,bytes,1024));
    assert(dma[4096]==12&&!iwl_post(0x88,bytes,4));
    iwl_cancel();assert(!iwl_rx_start());
    iwl_stopped();assert(iwl_rx_start());
    puts("PASS failed Wi-Fi stage fences page reuse and command TX until a proven stop");
    // Script one short NVM reply. Header, opcode, target and lengths
    // must match the read-only request. No NVM write path exists.
    csr[8/4]=0;
    csr[0x450/4]=0x806000;
    assert(!iwl_scheduler(0x807000));
    assert(iwl_scheduler(0x806000));
    UINT8 *reply=dma+4096*IWL_RX;
    reply[0]=76;reply[4]=0x88;reply[10]=64;reply[12]=1;reply[13]=0x5a;reply[16]=42;
    dma[1024]=1;
    assert(iwl_nvm(1,4)==reply+16&&wifi.replies==1&&wifi.bytes==64&&wifi.section==1);
    const UINT8 expected[]={0x88,0,0,0,0,0,1,0,0,0,0,8};
    assert(!memcmp(dma+2048,expected,sizeof expected));
    assert(dma[IWL_TX*4096+3]==1&&dma[IWL_TX*4096+8]==192);
    memcpy(reply+4096,reply,20);
    reply[4096+6]=1;reply[4096+14]=1;
    dma[1024]=2;
    assert(!iwl_nvm(1,4)&&wifi.replies==1&&wifi.nvm_status==1);
    memcpy(reply+8192,reply,20);
    reply[8192+6]=2;reply[8192]=12;
    dma[1024]=3;
    assert(!iwl_nvm(1,4)&&wifi.replies==1);
    assert(!iwl_nvm(1,4)&&wifi.commands==3);
    static UINT8 calibration[65536];wifi.cal=calibration;
    UINT8 record[]={1,0,2,0,3,4};
    assert(!iwl_phy_record(record,5)&&iwl_phy_record(record,6));
    record[0]=3;assert(!iwl_phy_record(record,6));
    UINT32 antenna=iwl_post(0x98,record,4);
    assert(antenna&&!channel_retire(&iwl_request,failed));
    assert(!iwl_post(0x6a,expected,12)&&wifi.commands==4);
    wifi.events=wifi.offset=0;
    reply[0]=4;reply[4]=0x98;reply[6]=2;
    reply[64]=4;reply[68]=0x98;reply[70]=3;
    assert(iwl_reply(antenna,0x98)==reply+64&&!channel_busy(&iwl_request));
    assert(iwl_post(0x6a,expected,12)&&dma[IWL_TX*4096+4*128+9]==1);
    assert(!iwl_post(0x6a,expected,12));
    wifi.events=0;wifi.offset=0;
    reply[0]=4;reply[4]=0x6b;
    reply[64]=4;reply[68]=4;
    assert(iwl_next(ticks()+hz)==reply&&iwl_next(ticks()+hz)==reply+64);
    iwl_cancel();iwl_stopped();
    assert(iwl_rx_start());
    static UINT8 payload[40*4096],css[16];
    IwlBundle fw={.css={0,16,css},.pages={0,sizeof payload,payload},.paged=sizeof payload};
    payload[sizeof payload-1]=17;
    csr[0x24/4]=1u<<27;
    wifi.commands=wifi.offset=wifi.events=0;
    reply[0]=4;reply[4]=0x4f;reply[5]=1;reply[6]=0;
    assert(iwl_paging(&fw)&&wifi.ack==1);
    assert(channel_live(&iwl_pages)&&!iwl_paging(&fw));
    UINT8 *cmd=dma+4096;
    assert(cmd[0]==0x4f&&cmd[1]==1&&cmd[4]==144);
    assert(iwl_le(cmd+8)==0x308&&iwl_le(cmd+16)==5);
    assert(iwl_le(cmd+40)==iwl_le(cmd+20)+33);
    assert(dma[4096*IWL_FRAMES-1]==17);
    assert(dma[4096*IWL_TX+3]==2);
    fw.paged++;assert(!iwl_paging(&fw));
    UINT8 b[96]={0};
    b[0]=42;b[4]=0x80;b[41]=4;memcpy(b+42,"Test",4);b[46]=3;
    for(unsigned n=0;n<50;n++)iwl_beacon(b,n);
    assert(!wlan.count);
    iwl_beacon(b,50);iwl_beacon(b,50);
    assert(wlan.count==1&&!strcmp(wlan.list[0].name,"Test"));
    b[41]=33;iwl_beacon(b,50);b[41]=4;b[42]=27;iwl_beacon(b,50);
    assert(wlan.count==1);
    assert(iwl_channel(0)==1&&iwl_channel(14)==36&&iwl_channel(50)==181);
    // Wrap through zero and keep the last eight pages behind the device.
    wifi.events=248;wifi.offset=0;dma[1024]=1;
    UINT8 *tail=reply+255*4096;
    tail[0]=4;tail[4]=0xc0;
    assert(iwl_next(0)==tail&&iwl_next(0)==reply);
    assert(wifi.events==256&&csr[0x1bc8/4]==248&&channel_pending(&iwl_rx)==248);
    assert(sta_supported(sta_rsn+2,20));
    UINT8 suites[20];memcpy(suites,sta_rsn+2,20);
    for(unsigned k=0;k<18;k++)assert(!sta_supported(suites,k));
    suites[18]=64;assert(!sta_supported(suites,20)); // mandatory management protection
    suites[18]=0;suites[17]=8;assert(!sta_supported(suites,20)); // SAE only
    suites[17]=2;suites[11]=2;assert(!sta_supported(suites,20)); // TKIP only
    suites[6]=255;assert(!sta_supported(suites,20));
    UINT8 wire[342];IPv4Lease other;
    lease_begin(&other,0x11223344,1);
    UINT8 radio[6]={2,4,6,8,10,12};
    assert(lease_request(wire,radio,&other)==342);
    assert(eq(wire+6,radio,6)&&eq(wire+70,radio,6)&&get32(wire+46)==other.xid);
    assert(!wired.xid&&!wired.addr&&!wired.server&&!wired.lease&&!wired.direct);
    const UINT8 *alive=NULL;
    wifi.events=0;csr[2]=0;dma[1024]=0;
    assert(iwl_alive(&alive)==IO_PENDING&&!alive);
    dma[1024]=1;reply[0]=8;reply[4]=1;reply[5]=0;reply[8]=0xfe;reply[9]=0xca;
    wifi.events=248;
    assert(iwl_alive(&alive)==IO_DONE&&alive==reply&&wifi.events==257);
    wifi.events=wifi.offset=0;
    reply[0]=12;reply[4]=15;
    assert(!iwl_next(ticks()-1)&&wifi.offset==0);
    assert(!wifi_take(0)&&wifi.deferred==reply&&wifi.offset==64);
    assert(!wifi_take(0)&&wifi.deferred==reply&&wifi.offset==64);
    assert(wifi_take(1)==reply&&!wifi.deferred&&wifi.offset==64);
    puts("PASS 8265 command deadline and deferred scan notification ownership");
    wifi.owned=1;
    sta.sent=sta.done=255;
    for(unsigned i=0;i<STA_SLOTS;i++)assert(sta_tx(0,radio,bytes,4));
    assert(!sta_tx(0,radio,bytes,4)&&channel_pending(&iwl_tx)==STA_SLOTS);
    assert(iwl_tx.end&&channel_expired(&iwl_tx,iwl_tx.end));
    // One wrong sequence, one valid station TX completion and its duplicate
    // precede the command reply on the same receive page.
    memset(reply+64,0,256);
    for(unsigned i=1;i<=3;i++){
        UINT8 *p=reply+64*i;
        p[0]=48;p[4]=0x1c;p[6]=i==1?0:255;p[7]=STA_TXQ;p[8]=1;p[44]=i;
    }
    reply[256]=4;reply[260]=0x98;reply[262]=wifi.commands;
    assert(iwl_runtime_cmd(0x98,bytes,4)&&sta.done==256&&sta.tx_result==2);
    assert(channel_pending(&iwl_tx)==STA_SLOTS-1&&sta_tx(0,radio,bytes,4));
    assert(channel_pending(&iwl_tx)==STA_SLOTS);
    // Legacy station TX has one status entry followed by the scheduler
    // read cursor. Reject short, aggregated, beyond-tail and wrong-queue reports.
    UINT8 *txdone=reply+64;
    txdone[48]=3;wifi.seq=STA_TXQ<<8;
    wifi.pkt_len=44;sta_tx_done(txdone);
    wifi.pkt_len=48;txdone[8]=2;sta_tx_done(txdone);
    txdone[8]=1;txdone[48]=9;sta_tx_done(txdone);
    txdone[48]=3;wifi.seq=0;sta_tx_done(txdone);
    assert(sta.done==256&&channel_pending(&iwl_tx)==STA_SLOTS);
    wifi.seq=(STA_TXQ<<8)|2;sta_tx_done(txdone);
    assert(sta.done==259&&channel_pending(&iwl_tx)==STA_SLOTS-3);
    puts("PASS 8265 TX_RSP v3 scheduler cursor validation and batch reclaim across wrap");
    UINT32 command=iwl_command_begin(1);
    assert(command&&!iwl_reply(command,0x98)&&channel_draining(&iwl_request));
    assert(!iwl_runtime_cmd(0x98,bytes,4));
    puts("PASS station TX credit and matching replies during commands, duplicate ACK and timeout");
    csr[2]=0;dma[1024]=249;
    assert(iwl_receive(&alive)==IO_FAILED&&channel_draining(&iwl_rx));
    assert(channel_draining(&iwl_tx)&&channel_draining(&iwl_pages));
    assert(!wifi.response&&!sta_tx(0,radio,bytes,4)&&!iwl_rx_start());
    iwl_stopped();
    assert(!channel_busy(&iwl_request)&&!channel_busy(&iwl_pages)&&!channel_busy(&iwl_tx));
    puts("PASS invalid RX producer quarantines pending radio DMA until stop");
    wifi.events=wifi.offset=0;dma[1024]=1;
    reply[0]=3;
    assert(iwl_rx_start()&&iwl_receive(&alive)==IO_FAILED&&channel_draining(&iwl_rx));
    iwl_stopped();
    csr[2]=0x22000000;
    assert(iwl_rx_start()&&iwl_alive(&alive)==IO_FAILED&&iwl_dma_done(NULL)==IO_FAILED);
    assert(channel_draining(&iwl_rx));
    puts("PASS 8265 pending, completed and failed firmware events");
    puts("PASS 8265 RX wrap, RSN compatibility and isolated WLAN DHCP identity");
    puts("PASS passive channel map, beacon bounds, duplicate and control-byte filtering");
    puts("PASS runtime paging layout, wide header, split DMA and oversize rejection");
    puts("PASS PHY record bounds, command lengths and packed receive notifications");
    puts("PASS read-only 8265 command descriptors, rejection, truncation and queue limit");
    puts("PASS simulated 8265 reclaim, radio switch, queue mapping, firmware staging and bank restoration");
}
