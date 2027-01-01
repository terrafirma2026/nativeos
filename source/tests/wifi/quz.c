#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drivers/network/wifi/quz/transport.c"
EngineChannel quz_channels[Q_COUNT];
static unsigned enabled;
int quz_enable_irq(void){enabled++;return 1;}
static unsigned kicks;
void quz_kick(void){kicks++;}
static unsigned beacons;
void quz_beacon(void){beacons++;}
static void heartbeat(void){
    BootResult r={.client=&client,.keysSet=2,.link.bound=true,.peer.channel=6};
    uint8_t desc[88]={[0]=40,[12]=3,[34]=6,[48]=0x80};
    receive_ip(desc,sizeof desc,&r);
    assert(beacons==1);
    desc[64]=1;
    receive_ip(desc,sizeof desc,&r);
    desc[64]=0;desc[34]=1;
    receive_ip(desc,sizeof desc,&r);
    desc[34]=6;desc[12]=0;
    receive_ip(desc,sizeof desc,&r);
    assert(beacons==1);
}
static unsigned elapsed;
void quz_settle(unsigned us){
    elapsed+=us;
    if(us==2500)assert(reg32(control)==4);
    if(us==1500)assert(reg32(control)==13);
    write_reg(control,reg32(control)|1);
}
uint64_t quz_due(unsigned ms){return ms;}
void quz_input(uint8_t *p,unsigned n){(void)p;(void)n;}
static void counts(unsigned live,unsigned draining){
    unsigned a=0,b=0;
    for(unsigned i=0;i<Q_COUNT;i++){
        a+=channel_live(quz_channels+i);
        b+=channel_draining(quz_channels+i);
    }
    assert(a==live&&b==draining);
    printf("Wi-Fi %u / %u\n",a,b);
}
static void interrupts(void){
    static uint32_t regs[4096];
    base=(uint8_t *)regs;
    irq_mode=IRQ_MSIX;
    assert(quz_interrupts()&&enabled==1&&reg32(12)==0);
    assert(base[RX_IVAR]==128&&base[FH_IVAR+5]==129&&base[HW_IVAR]==129);
    assert(base[HW_IVAR+25]==129&&!base[HW_IVAR+8]&&reg32(0x44c)==1u<<25);
    assert(reg32(FH_MASK)==~(uint32_t)FH_EVENTS&&reg32(HW_MASK)==~(uint32_t)HW_EVENTS);
    write_reg(FH_CAUSE,3);write_reg(HW_CAUSE,257);write_reg(AUTO_MASK,0);
    assert(quz_ack()==1&&reg32(FH_CAUSE)==1&&reg32(HW_CAUSE)==1&&reg32(AUTO_MASK)==3);
    write_reg(HW_CAUSE,0);write_reg(FH_CAUSE,FH_ERROR);write_reg(AUTO_MASK,0);
    assert(quz_ack()<0&&!reg32(AUTO_MASK));
    write_reg(FH_CAUSE,0);write_reg(HW_CAUSE,1u<<25);
    assert(quz_ack()<0&&!reg32(AUTO_MASK));
    quz_mask();
    assert(!irq_mode&&reg32(FH_MASK)==~0u&&reg32(HW_MASK)==~0u);
    irq_mode=IRQ_MSI;
    assert(quz_interrupts()&&reg32(12)==CSR_EVENTS);
    write_reg(8,0x80000001);
    assert(quz_ack()==1&&reg32(16)==0x40030000);
    quz_mask();
    irq_mode=IRQ_INTX;
    assert(quz_interrupts());
    write_reg(12,0);
    assert(quz_ack()==1&&reg32(12)==CSR_EVENTS);
    write_reg(12,0);
    write_reg(8,~0u);
    assert(quz_ack()<0&&!reg32(12));
    quz_mask();
    assert(!reg32(12)&&enabled==3);
    puts("PASS QuZ MSI-X IVAR, cause acknowledgement, errors, MSI and INTx rearm");
}
static void queued_beacon(uint8_t *dma){
    rx=(BootResult){.client=&client,.keysSet=2,.link.bound=true,.peer.channel=6,.sent=2,.txDone=true};
    assert(begin(Q_RX,0));
    for(unsigned i=0;i<17;i++){
        dma[usedAt+i*4]=i+1;
        uint8_t *p=dma+rxAt+i*page;
        p[0]=92;p[4]=0xc1;p[7]=0x80;
        uint8_t *desc=p+8;
        desc[0]=40;desc[12]=3;desc[34]=i==8?6:1;desc[48]=0x80;
    }
    uint32_t cutoff=0;
    beacons=kicks=0;
    dma[statusAt]=9;
    assert(!quz_dispatch(dma,1,5000)&&rx.received==8&&kicks==1&&!beacons);
    assert(!quz_rx_drained(&cutoff)&&cutoff==9);
    // Unrelated arrivals keep the ring busy, but the original tail is fixed.
    dma[statusAt]=17;
    assert(!quz_dispatch(dma,0,5001)&&rx.received==16&&kicks==2&&beacons==1);
    assert(quz_rx_drained(&cutoff)&&cutoff==9);
    assert(!quz_dispatch(dma,0,5002)&&rx.received==17&&kicks==2);
    quz_cancel_channels();
    quz_idle_channels();
    memset(dma,0,dmaBytes);
}
static void transfers(uint8_t *dma){
    static uint32_t regs[4096];
    uint8_t packet[64]={0};
    base=(uint8_t *)regs;
    queued_beacon(dma);
    assert(clock_ready(4,0x15,5,2500)&&elapsed==2500);
    assert(clock_ready(8,0x11,1,1500)&&elapsed==4000);
    write_reg(control,~0u);
    assert(!clock_ready(4,0x15,5,2500)&&elapsed==4000);
    write_reg(control,0);
    rx=(BootResult){.dataQueue=3,.link.bound=true};
    assert(begin(Q_RX,0));
    counts(1,0);
    assert(quz_queue(packet,sizeof packet)&&!quz_dispatch(dma,0,0));
    assert(quz_queue(packet,sizeof packet));
    counts(2,0);
    uint32_t old=tickets[Q_TX];
    Engine e={749,UINT64_MAX};
    channel_due(quz_channels+Q_TX,&e);
    assert(e.delay==1&&!quz_dispatch(dma,0,749));
    assert(!strcmp(quz_dispatch(dma,0,750),"QuZ TX timeout"));
    counts(0,2);
    assert(!quz_queue(packet,sizeof packet)&&!begin(Q_TX,900));
    // A completion from the fenced ring cannot reach the station.
    dma[statusAt]=1;dma[usedAt]=1;
    uint8_t *late=dma+rxAt;
    late[0]=52;late[4]=0x1c;late[8]=1;late[44]=3;late[48]=1;late[52]=1;
    assert(!strcmp(quz_dispatch(dma,1,751),"QuZ offline")&&!rx.received);
    assert(!channel_retire(quz_channels+Q_TX,old));
    assert(!channel_cancel(quz_channels+Q_TX,old)&&!begin(Q_TX,901));
    counts(0,2);
    // Only the owner can supply this simulated confirmed reset.
    memset(dma,0,dmaBytes);
    quz_idle_channels();
    counts(0,0);
    rx=(BootResult){.dataQueue=3,.link.bound=true};
    assert(begin(Q_RX,0));
    assert(quz_queue(packet,sizeof packet)&&!quz_dispatch(dma,0,0));
    assert(!channel_retire(quz_channels+Q_TX,old));
    assert(channel_active(quz_channels+Q_TX,tickets[Q_TX]));
    dma[statusAt]=1;dma[usedAt]=1;
    uint8_t *p=dma+rxAt;
    p[0]=52;p[4]=0x1c;p[8]=1;p[44]=3;p[48]=1;p[52]=1;
    assert(!quz_dispatch(dma,1,750)&&!rx.link.pending);
    counts(1,0);
    assert(!channel_expired(quz_channels+Q_TX,900));
    rx.scanning=true;rx.submitted=1;
    assert(begin(Q_CMD,1200));
    dma[statusAt]=2;dma[usedAt+4]=2;
    p+=page;
    p[0]=4;p[4]=0x0d;dma[commandData]=0x0d;
    p+=64;p[0]=20;p[4]=15;p[7]=128;p[14]=1;
    assert(!quz_dispatch(dma,1,910)&&rx.scanStatus==1&&rx.replies==1);
    counts(1,0);
    e=(Engine){1000,UINT64_MAX};
    for(unsigned i=0;i<Q_COUNT;i++)channel_due(quz_channels+i,&e);
    assert(e.delay==UINT64_MAX);
    quz_cancel_channels();
    counts(0,1);
    quz_idle_channels();
    counts(0,0);
    puts("PASS QuZ TX deadline, quarantine, late ticket, reset, IRQ TX, command and scan");
}
int main(void){
    interrupts();
    heartbeat();
    uint8_t packet[1514]={0};
    assert(!quz_queue(packet,14));
    rx.link.bound=true;
    assert(!quz_queue(packet,13)&&!quz_queue(packet,1515));
    assert(quz_queue(packet,sizeof packet)&&!quz_queue(packet,14));
    bytes=0;rx.link.bound=false;
    Network net = {0};
    net.privacy=true;net.length=4;net.interval=100;net.channel=6;
    memcpy(net.ssid,"home",4);
    assert(parse_rsn(requestRsn+2,sizeof requestRsn-2,&net));
    assert(personal(&net));
    Catalog list = {0};
    net.energy=70;add(&list,&net);
    net.energy=40;add(&list,&net);
    net.energy=60;add(&list,&net);
    assert(list.count==1&&list.entries[0].energy==40);
    net.channel=36;add(&list,&net);
    assert(list.count==2&&list.entries[1].channel==36);
    rx=(BootResult){.targetSize=4,.allowed={6},.channels=1};
    memcpy(rx.target,net.ssid,4);
    record(&rx,&net,NULL);
    assert(rx.seen&&!rx.selected&&!rx.catalog.count);
    net.channel=6;record(&rx,&net,NULL);
    assert(rx.selected&&rx.catalog.count==1&&rx.peer.energy==60);
    net.energy=35;record(&rx,&net,NULL);
    assert(rx.catalog.count==1&&rx.peer.energy==35);
    net.pmfRequired=true;assert(!personal(&net));
    Firmware fw;
    static uint8_t image[QUZ_BYTES],dma[dmaBytes];
    transfers(dma);
    assert(!parse_firmware(image,sizeof image,&fw));
    puts("PASS QuZ subsystem, WPA2 compatibility and scan deduplication");
    const char *path=getenv("QUZ_IMAGE");
    if(path){
        FILE *file=fopen(path,"rb");assert(file);
        assert(fread(image,1,sizeof image,file)==sizeof image&&fgetc(file)==EOF);
        fclose(file);
        assert(parse_firmware(image,sizeof image,&fw));
        assert(!prepare(dma,1,image,&fw));
        assert(prepare(dma,0x100000,image,&fw));
        assert(((Context *)dma)->freeRing==0x100000+freeAt);
        image[72]^=1;assert(!parse_firmware(image,sizeof image,&fw));
        puts("PASS QuZ API 77 image, DMA layout and rejection of modified API version");
    }
}
