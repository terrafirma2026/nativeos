// DMA and interrupt simulation. No physical NIC, host network or timing dependency.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "network/host.h"
static struct {unsigned rng,console;uint8_t keys[64];} hw;
static struct {const char *driver;} arm_device[2];
static uint32_t regs[2][0x5000/4];
static uint64_t now=1,hz=1000;
static uint64_t arm_ticks(void){return now;}
static uint64_t arm_ms(void){return now;}
static void arm_log(const char *s){(void)s;}
static void arm_ssh_status(unsigned status){assert(!status);}
static unsigned speed,ip;
static void arm_network(unsigned phase,uint32_t addr,unsigned mbps){ip=addr;speed=mbps;}
static uint32_t read32(uintptr_t base){return *(uint32_t *)base;}
static void write32(uintptr_t base,uint32_t v){
    uint32_t *reg=(uint32_t *)base;
    if(reg==&regs[0][15]||reg==&regs[1][15])*reg&=~v;
    else *reg=v;
}
static int gic_route(unsigned id,int on){return id==277||id==282;}
static int arm_dma_window(const void *p,uint64_t n){return p&&!((uintptr_t)p&4095)&&(uintptr_t)p+n<=UINT32_MAX;}
static int entropy,limit;
static int arm_smccc(unsigned fn,uint64_t a,uint64_t b,uint32_t *word){
    if(fn==0x84000050)return 0x10000;
    if(fn==0x84000051)return a==0x84000053?0:-1;
    assert(fn==0x84000053&&a==32);
    if(!entropy||entropy==limit)return -3;
    *word=entropy++;
    return 0;
}
#include "drivers/board/entropy_smccc.h"
#include "drivers/network/ethernet/rtl8125.h"
NetworkHost net_host;
static unsigned opened,closed;
void transport_open(uint32_t addr,const uint8_t *seed,const uint8_t *keys){
    assert(!keys&&addr==ip&&seed[0]&&seed[28]);
    for(unsigned i=0;i<8;i++)assert(seed[i*4]==33+i);
    opened++;
    static NativeNetwork api;
    net_host.api=&api;
}
void transport_close(void){closed++;net_host.api=NULL;}
void transport_receive(const uint8_t *p,unsigned n){assert(0);}
uint64_t transport_turn(void){return 1000000;}
static _Alignas(4096) Area areas[2];
static unsigned used;
static void *allocate(uint32_t key,unsigned n){
    assert(n*4096==sizeof(Area)&&used<2);
    return &areas[used++];
}
static void signal_port(unsigned i,unsigned bits){
    regs[i][15]|=bits;
    assert(rtl_irq(i?282:277)&&!regs[i][15]&&rtl_pending());
    rtl_step();
}
static void finish(unsigned i){
    regs[i][0x34/4]=0;
    now+=10;
    rtl_step();
}
static void packet(unsigned n){
    ring->r[rd].flags=SINGLE|(n+4);
    signal_port(0,1);
}
static void dhcp(unsigned type){
    uint8_t *p=ring->in[rd];
    unsigned last=(wr+NT-1)%NT;
    assert(ring->t[last].flags&OWN);
    memcpy(p,ring->out[last],342);
    ring->t[last].flags=0;
    signal_port(0,4);
    assert(!channel_pending(&eth_tx));
    put16(p+34,67);put16(p+36,68);
    p[42]=2;put32(p+58,0xc0000202);
    uint8_t opts[]={53,1,type,54,4,192,0,2,1,51,4,0,0,0,60,255};
    memcpy(p+282,opts,sizeof opts);
    packet(342);
}
static unsigned batch_calls,cancels;
static void cancel_batch(void){cancels++;entropy_batch.event=0;}
static uint64_t batch(uint32_t *out,uint64_t time){
    batch_calls++;
    if(!entropy_batch.event)return time+10;
    entropy_batch.event=0;
    for(unsigned i=0;i<8;i++)out[i]=33+i;
    return 0;
}
static void deferred_seed(void){
    entropy_batch.request=batch;
    entropy_batch.cancel=cancel_batch;
    // A complete firmware response needs no controller request.
    entropy=1;
    assert(!entropy_collect(now,hz)&&!batch_calls);
    for(unsigned i=0;i<8;i++)assert(entropy_seed.words[i]==i+1);
    entropy_clear();
    // Three firmware words, then a pending TRNG interrupt and lease loss.
    entropy=1;limit=4;
    arm_link_lost();
    arm_transport(0,0);
    assert(!opened&&entropy==4&&batch_calls==1&&arm_net_deadline(UINT64_MAX)==now+10);
    arm_transport(0,0);assert(batch_calls==1);
    entropy_batch.event=1;
    arm_link_lost();
    assert(cancels==1&&!entropy_batch.event);
    for(unsigned i=0;i<8;i++)assert(!entropy_seed.words[i]);
    // No firmware service. A new lease must wait for its own completion.
    hw.rng=0;
    arm_transport(0,0);assert(!opened&&batch_calls==2);
    entropy_batch.event=1;
    assert(!arm_net_deadline(UINT64_MAX));
    arm_transport(0,0);assert(opened==1&&batch_calls==3&&!entropy_batch.event);
    for(unsigned i=0;i<8;i++)assert(!entropy_seed.words[i]);
}
int main(void){
    for(unsigned i=0;i<2;i++){
        uintptr_t base=(uintptr_t)regs[i];
        regs[i][0]=2+i*2;
        assert(!rtl_attach(base,277,i));
        regs[i][16]=0x64100000;
        regs[i][0x6c/4]=i?18:1026;
        assert(rtl_attach(base,i?282:277,i));
    }
    assert(!rtl_irq(37)&&rtl_deadline(2000)==11);
    board_net_start(allocate);
    rtl_step();
    assert(!used&&!speed);
    regs[1][0x34/4]=0;
    finish(0);
    assert(speed==2500&&wired.phase==NET_OFFER&&mac[0]==2&&used==1);
    assert(R16(0x90)==1&&R32(0x38)==RTL_EVENTS&&regs[1][14]==RTL_LINK);
    assert(R32(0xe4)==(uintptr_t)ring->r&&R32(0x20)==(uintptr_t)ring->t);
    dhcp(2);assert(wired.phase==NET_ACK);
    dhcp(5);assert(wired.phase==NET_ONLINE&&ip==0xc0000202);
    arm_transport(0,0);
    assert(!web_online&&!opened&&arm_net_deadline(UINT64_MAX)==now+100);
    now+=100;assert(entropy_seed.retries==1);
    deferred_seed();
    assert(opened==1);
    for(unsigned i=0;i<NR+1;i++){
        uint8_t *p=ring->in[rd];
        memset(p,0,60);
        p[6]=p[22]=8;
        put16(p+12,0x806);put16(p+14,1);put16(p+16,0x800);
        put16(p+18,0x604);put16(p+20,1);put32(p+38,ip);
        unsigned slot=wr;
        packet(60);
        assert(ring->out[slot]==p&&be16(p+20)==2&&get32(p+28)==ip);
        ring->t[slot].flags=0;
        signal_port(0,4);
    }
    assert(swaps==NR+1&&rd==3&&!rx_held);
    for(unsigned j=0;j<33;j++)ring->r[(rd+j)%NR].flags=SINGLE|3;
    signal_port(0,1);assert(dropped==32&&rtl_pending());
    rtl_step();assert(dropped==33&&!rtl_pending());
    regs[0][0x6c/4]=0;
    signal_port(0,RTL_LINK);
    assert(!ip&&speed==1000&&mac[0]==4&&used==2&&ring==areas+1);
    arm_transport(0,0);assert(closed==1);
    finish(0);
    regs[0][0x6c/4]=10;
    signal_port(0,RTL_LINK);
    assert(speed==1000);
    signal_port(1,RTL_FAULT);
    assert(speed==100&&used==2&&ring==areas);
    now+=10;rtl_step();assert(!net.ports[1].irq&&!arm_device[1].driver);
    regs[0][0x6c/4]=0;
    signal_port(0,RTL_LINK);
    finish(0);
    assert(!speed&&!ip&&!rtl_pending()&&rtl_deadline(UINT64_MAX)==UINT64_MAX);
    puts("PASS RTL8125B DHCP, deferred seed, cancellation, ARP, ring wrap, bounded RX, failover and reset timeout");
}
