// Offline descriptor simulation. Only the in-memory register fixture is used.
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>
static uint16_t intr_read(void);
static void intr_ack(uint16_t);
#define RTL_INTR_STATUS() intr_read()
#define RTL_INTR_ACK(bits) intr_ack(bits)
#include "native.c"
#include "nic.h"
static Area simulated __attribute__((aligned(4096)));
static UINT16 registers[56];

static unsigned reads,acks_rx,race_irq;
static UINT16 race_status;
static void intr_ack(uint16_t bits){
    if(bits==RTL_RX)acks_rx++;
    if(R16(0x3e)!=0xffff)R16(0x3e)&=~bits;
}
static uint16_t intr_read(void){
    reads++;
    // Events can race the posted acknowledgement and its read-back.
    if(race_irq){ether_irqs++;race_irq=0;}
    R16(0x3e)|=race_status;
    race_status=0;
    return R16(0x3e);
}
static void rx_test(void){
    UINT64 now=1000;
    msi_live=1;lease_due=now+500;
    ring->r[rd].flags=SINGLE|64;
    R16(0x3e)=RTL_RX|RTL_TX;reads=acks_rx=0;
    assert(ether_online()&&R16(0x3e)==RTL_TX&&acks_rx==1&&reads==1);
    assert(!ether_delay(now,1000));
    UINT8 *p;
    assert(receive(&p)==60);
    release_rx();
    assert(ether_delay(now,1000)==500&&ether_quiet(now+1)&&reads==1);
    // An arriving packet is visible even before the interrupt.
    ring->r[rd].flags=SINGLE|64;
    assert(!ether_quiet(now+2));
    race_irq=1;R16(0x3e)=RTL_RX;
    assert(ether_online()&&!quiet_until);
    race_status=0x20;
    assert(!ether_online()&&!quiet_until&&!R16(0x3e));
    R16(0x3e)=0xffff;
    assert(!ether_online()&&!quiet_until);
    R16(0x3e)=0x51;
    assert(ether_online()&&R16(0x3e)==0x50&&!quiet_until);
    assert(receive(&p)==60);
    release_rx();
    assert(!ether_delay(now+2,300)&&!link_changed()&&overflows==1&&!R16(0x3e));
    // A burst or a busy TX slot must keep the original coalesced RX edge.
    ring->r[rd].flags=ring->r[rd+1].flags=SINGLE|64;
    R16(0x3e)=RTL_RX;
    assert(ether_online()&&R16(0x3e)==RTL_RX&&!quiet_until);
    ring->r[rd+1].flags=OWN;ring->t[wr].flags=OWN;
    assert(ether_online()&&R16(0x3e)==RTL_RX&&!quiet_until);
    ring->t[wr].flags=0;
    lease_due=now+30;race_status=RTL_RX;
    assert(ether_online()&&R16(0x3e)==RTL_RX&&!quiet_until);
    assert(ether_online()&&quiet_until==lease_due);
    quiet_until=lease_due=0;frames=overflows=0;
    ring_init();
    puts("PASS single-read RX acknowledgement, raced MSI, link, overflow, burst and TX credit");
}
static void quiet_test(void){
    UINT8 *packet;
    UINT64 now=1000;
    hz=1000000;msi_live=1;ether_irqs=4;
    R16(0x3e)=0;
    // Unrelated wakes during acquisition should not touch IntrStatus.
    quiet_irq=ether_irqs;
    unsigned before=reads;
    assert(!lease_due&&ether_delay(now,200000)==200000&&!quiet_until);
    assert(reads==before);
    ether_irqs++;assert(!ether_delay(now,200000));
    lease_due=now+500000;
    R8(0x6c)=18;
    assert(ether_online());
    R8(0x6c)=0;
    assert(ether_online());
    assert(ether_delay(now+2000,200000)==200000);
    ether_irqs++;
    assert(!ether_quiet(now+2001));
    R16(0x3e)=0x20;
    assert(!ether_online());
    R16(0x3e)=0xffff;
    assert(!ether_online());
    R16(0x3e)=0;msi_live=0;
    assert(!ether_online());
    msi_live=1;
    assert(ether_delay(now,200000)==200000&&quiet_until==lease_due);
    // An unrelated timer never shortens the lease into a poll.
    assert(ether_quiet(now+10)&&ether_delay(now+100,200000)==200000);
    R16(0x3e)=0x20;ether_irqs++;
    assert(!ether_delay(now+101,400)&&!ether_quiet(now+101));
    assert(!quiet_until&&link_changed());
    R16(0x3e)=0;
    assert(ether_delay(now,300)==300);
    ether_irqs++;
    assert(!ether_delay(now,300)&&!ether_quiet(now)&&!quiet_until);
    // DMA can arrive before its MSI. A malformed frame is still recycled.
    assert(ether_delay(now,300)==300&&ether_quiet(now));
    ring->r[rd].flags=64;
    assert(!ether_delay(now,300)&&!ether_quiet(now)&&!quiet_until);
    assert(!receive(&packet)&&rd==1&&dropped==1);
    assert(ether_delay(now,300)==300&&ether_quiet(now));
    ring->t[wr].flags=OWN;
    assert(!ether_quiet(now)&&!tx_credit()&&tx_blocked&&!quiet_until);
    assert(ether_delay(now,300)==300);
    ring->t[wr].flags=0;
    assert(!ether_delay(now,300)&&tx_credit()&&!tx_blocked);
    R16(0x3e)=0;
    lease_due=now+80;
    assert(ether_delay(now,300)==80&&!ether_delay(now+80,300)&&!ether_quiet(now+80));
    msi_live=0;
    assert(ether_delay(now,300)==300&&!quiet_until);
    msi_live=1;R16(0x3e)=0xffff;
    assert(ether_delay(now,200000)==200000&&!quiet_until);
    lease_due=0;
    dropped=frames=0;
    ring_init();
    puts("PASS quiet MSI deadline, link change, DMA before IRQ, TX credit and lease");
}
static UINT8 *deliver(const UINT8 *pkt,UINTN size,UINT32 flags){
    assert(size<=1514);
    unsigned i=rd;
    UINT8 *p=NULL;
    assert(!rx_held&&(ring->r[i].flags&OWN));
    assert(ring->r[i].buf==(UINTN)ring->in[i]);
    cp(ring->in[i],pkt,size);
    ring->r[i].flags=(ring->r[i].flags&END)|flags|(size+4);
    UINTN n=receive(&p);
    assert(n==((flags&SINGLE)==SINGLE && !(flags&0x00200000)?size:0));
    if(n){
        assert(rx_held&&p==ring->in[i]&&eq(p,pkt,n));
        assert(channel_active(&eth_rx,rx_held)&&channel_pending(&eth_rx)==NR-1);
        UINT8 *other;
        assert(!receive(&other)&&!other&&rd==i&&!(ring->r[i].flags&OWN));
    }else assert(!p&&!rx_held);
    return p;
}
static void release_check(void){
    unsigned i=rd;
    assert(rx_held);
    release_rx();release_rx();
    assert(channel_pending(&eth_rx)==NR);
    assert(!rx_held&&rd==(i+1)%NR);
    assert(ring->r[i].flags==(OWN|RX_BYTES|(i==NR-1?END:0)));
    assert(ring->r[i].buf==(UINTN)ring->in[i]);
}
static void unique_slots(void){
    unsigned seen[NR+NT]={0};
    for(unsigned i=0;i<NR+NT;i++){
        UINT8 *p=i<NR?ring->in[i]:ring->out[i-NR];
        UINTN offset=(UINTN)p-(UINTN)ring->slots;
        assert(offset%2048==256&&offset/2048<NR+NT&&!seen[offset/2048]++);
    }
}
static void virtual_ring(void){
    static VRing rx,tx;
    static UINT16 bell[2];
    VCommon regs={0};
    virt.common=&regs;
    UINT8 config[8]={0};
    virt.config=config;
    quiet_irq=ether_irqs;
    assert(ether_online());
    ether_irqs++;
    assert(!ether_online());
    config[6]=1;ether_irqs++;
    assert(ether_online());
    virt.rx=(VQueue){.mem=&rx,.notify=bell};
    virt.tx=(VQueue){.mem=&tx,.notify=bell+1};
    tx_blocked=0;
    ring_cancel();
    ring_init();
    assert(rx.avail==NR&&rx.desc[0].flags==2&&rx.desc[0].bytes==VNET_HEADER+RX_BYTES);
    UINT8 *p=ring->in[7],*frame;
    memset(p-VNET_HEADER,0,VNET_HEADER);
    p[-VNET_HEADER]=2; // DATA_VALID must not leak into the swapped TX buffer.
    rx.done[0]=(VUsed){7,VNET_HEADER+64};rx.used=1;
    assert(ether_ready()&&receive(&frame)==64&&frame==p);
    assert(send_reply(64)&&tx.avail==1&&bell[1]==1);
    assert(tx.desc[0].addr==(UINTN)(p-VNET_HEADER)&&tx.desc[0].bytes==64+VNET_HEADER);
    assert(!p[-VNET_HEADER]);
    release_rx();
    assert(rx.avail==NR+1&&rx.ids[0]==7&&ring->in[7]!=p);
    tx.done[0]=(VUsed){0,0};tx.used=1;
    assert(ether_delay(0,10000)==10000&&!channel_busy(&eth_tx));
    assert(!ether_ready()&&!virt.failed);
    // Exercise every flag combination and a GSO packet across a ring wrap.
    for(unsigned flags=0;flags<=256;flags++){
        unsigned i=rx.used%NR,before=dropped;
        UINT8 *h=ring->in[i]-VNET_HEADER;
        h[0]=(UINT8)flags;
        h[1]=flags==256;
        rx.done[i]=(VUsed){i,VNET_HEADER+64};rx.used++;
        if(flags==0||flags==2){
            assert(receive(&frame)==64&&frame==ring->in[i]);
            release_rx();
        }else assert(!receive(&frame)&&!frame&&dropped==before+1);
        assert(!rx_held&&!virt.failed&&rx.avail==NR+rx.used&&rx.ids[i]==i);
    }
    rx.done[rx.used%NR]=(VUsed){NR,64};rx.used++;
    assert(!receive(&frame)&&virt.failed);
    virt.common=NULL;virt.config=NULL;
    puts("PASS VirtIO RX flags, GSO rejection, TX swap, ring wrap and invalid completion");
}
int main(int argc,char **argv){
    test_nic();
    assert(argc==2&&cache_supported());
    FILE *f=fopen(argv[1],"rb");assert(f);
    uint32_t h[6];assert(fread(h,4,6,f)==6&&h[0]==0xa1b2c3d4&&h[5]==1);
    assert((UINTN)registers<=0xffffffffu-0x3e);
    bar=(UINT32)(UINTN)registers;
    ring=&simulated;
    ring_init();assert(flush_lines==NR*24);
    UINT8 *p;
    assert(!receive(&p)&&!p&&!rd);
    deliver(rx,60,SINGLE);release_check();
    assert(flush_lines==NR*24+25);
    dma_coherent=1;flush_lines=frames=0;
    ring_init();unique_slots();
    quiet_test();
    rx_test();
    R16(0x3e)=0xffff;
    assert(link_changed()<0&&!overflows);
    quiet_irq=ether_irqs;
    assert(ether_delay(0,1000000)==1000000&&ether_delay(0,45)==45);
    R16(0x3e)=RTL_RX_LINK;ether_irqs++;
    assert(ether_delay(0,1000000)==0);
    // W1C clears only the bits acknowledged by the driver.
    R16(0x3e)=0x71;
    assert(link_changed()&&!R16(0x3e)&&overflows==1);
    assert(!receive(&p)&&overflows==1);
    ring->r[rd].flags=SINGLE|64;
    R16(0x3e)=0x71;
    assert(link_changed()&&R16(0x3e)==0x51&&overflows==1);
    R16(0x3e)=0x51;
    assert(!link_changed()&&R16(0x3e)==0x51&&overflows==1);
    quiet_irq=ether_irqs;
    puts("PASS shared link and empty-ring acknowledgement, deferred RX with queued data");
    R16(0x3e)=0;
    ring->t[wr].flags=OWN;
    assert(!lab_tx()&&tx_blocked&&R16(0x3c)==(RTL_RX_LINK|RTL_TX));
    assert(ether_delay(0,500)==500&&ether_delay(0,10)==10);
    assert(!rx_held&&!rd&&!wr);
    ring->t[wr].flags=0;
    assert(!ether_delay(0,500)&&lab_tx()==ring->out[wr]+14&&!tx_blocked&&R16(0x3c)==RTL_RX_LINK);
    assert(!ether_delay(0,500));
    msi_live=0;ring->t[wr].flags=OWN;
    assert(!tx_credit()&&ether_delay(0,500)==500&&R16(0x3c)==RTL_RX_LINK);
    ring->t[wr].flags=0;assert(tx_credit()&&!tx_blocked);
    ring_init();
    puts("PASS TX credit wake, pending RX retained, interrupt mask restore and no polling deadline");
    UINT8 buf[4][342];
    for(int i=0;i<4;i++)assert(fread(h,4,4,f)==4&&h[2]==342&&fread(buf[i],1,342,f)==342);
    fclose(f);
    for(int i=0;i<1024;i++){
        lease_begin(&wired,get32(buf[0]+46),0);
        assert(lease_request(tx_buffer(),mac,&wired)==342&&eq(ring->out[wr],buf[0],342));
        assert(lease_reply(deliver(buf[1],342,SINGLE|0x02040000),342,mac,&wired));release_check();
        assert(lease_request(tx_buffer(),mac,&wired)==342&&eq(ring->out[wr],buf[2],342));
        assert(lease_reply(deliver(buf[3],342,SINGLE|0x02040000),342,mac,&wired));release_check();
        assert(wired.lease==43200&&wired.addr==0xc0a801df);
    }
    assert(!rd&&frames==2048&&!dropped);
    deliver(buf[3],342,0x10000000);deliver(buf[3],342,SINGLE|0x00200000);
    assert(dropped==2);
    for(unsigned i=0;i<4*NR;i++){
        UINTN n=i%2?1514:42;
        memset(rx,i,n);
        unsigned r=rd,t=wr;
        UINT8 *packet=deliver(rx,n,SINGLE);
        UINT8 *spare=ring->out[t];
        ring->t[t].flags|=OWN;
        assert(!tx_buffer()&&!send_reply(n)&&spare==ring->out[t]&&ring->in[r]==packet);
        ring->t[t].flags&=~OWN;
        assert(!send_reply(1515)&&send_reply(n));
        assert(ring->out[t]==packet&&ring->t[t].buf==(UINTN)packet&&ring->in[r]==spare);
        assert(ring->t[t].flags==(OWN|SINGLE|(t==NT-1?END:0)|(n<60?60:n)));
        assert(eq(packet,rx,n));
        for(unsigned j=n;j<60;j++)assert(!packet[j]);
        release_check();
        if(!wr)unique_slots();
    }
    assert(!flush_lines&&swaps==4*NR&&sent==swaps);
    puts("PASS coherent and explicit DMA, single borrow, busy TX, buffer swaps, padding and wrap");
    assert(channel_pending(&eth_tx)==NT&&!tx_buffer());
    ring->t[wr].flags&=~OWN;
    assert(tx_buffer()&&tx_buffer()&&channel_pending(&eth_tx)==NT-1);
    unsigned old_rx=channel_ticket(&eth_rx),old_tx=channel_ticket(&eth_tx);
    unsigned held=rd;
    assert(deliver(rx,60,SINGLE));
    ring_cancel();
    release_rx();
    assert(channel_draining(&eth_rx)&&channel_draining(&eth_tx));
    assert(!(ring->r[held].flags&OWN)&&!tx_buffer()&&!send(60));
    ring->r[rd].flags=SINGLE|64;
    assert(!receive(&p)&&!p);
    // Simulate the controller reset before reusing descriptor storage.
    ring_init();
    assert(!channel_retire(&eth_rx,old_rx)&&channel_pending(&eth_rx)==NR);
    assert(tx_buffer()&&send(60)&&!channel_retire(&eth_tx,old_tx));
    assert(channel_pending(&eth_tx)==1);
    unique_slots();
    puts("PASS RTL grouped admission, TX reclaim, late RX fencing and reset generations");
    assert(tx_buffer()&&send(60)&&tx_buffer()&&send(60));
    // TxPoll may be lost during a burst. Re-ring only after actual progress
    // and leave a later completion behind its older owned descriptor.
    R8(0x38)=0;
    ring->t[2].flags&=~OWN;
    assert(!link_status(RTL_TX)&&!R8(0x38)&&channel_pending(&eth_tx)==3);
    ring->t[0].flags&=~OWN;
    assert(!link_status(RTL_TX)&&R8(0x38)==0x40&&channel_pending(&eth_tx)==2);
    R8(0x38)=0;
    assert(!link_status(RTL_TX)&&!R8(0x38)&&channel_pending(&eth_tx)==2);
    ring->t[1].flags&=~OWN;
    assert(!link_status(RTL_TX)&&!R8(0x38)&&!channel_busy(&eth_tx));
    puts("PASS RTL in-order completion and lost TxPoll recovery after a partial burst");
    virtual_ring();
    return 0;
}
