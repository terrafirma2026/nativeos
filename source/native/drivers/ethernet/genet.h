// BCM2711 GENET v5. Ring 16 receives unclassified packets. No priority queues.
// The SCB maps low RAM directly. DMA owns whole cache lines until completion.
#include "platform/types.h"
#include "network/wire.h"
enum { RX=0x2000,TX=0x4000,RING=0x1000,CFG=0x1040,COUNT=32,FRAME=2048,
       STATUS=64,PAD=2,UP=16,DOWN=32,RECEIVED=1<<13,MDIO=1<<23,
       EVENTS=UP|DOWN|RECEIVED|MDIO };
static struct {
    uint16_t consumer,producer;
    volatile unsigned event;
    uint64_t due;
    unsigned active,mbps,reg,advertised,latched;
} net;
static uint8_t rx_mem[COUNT][FRAME] __attribute__((aligned(64)));
static uint8_t tx_mem[COUNT][FRAME] __attribute__((aligned(64)));
static void gen_set(unsigned off,uint32_t value){write32(hw.genet+off,value);}
static uint32_t gen_get(unsigned off){return read32(hw.genet+off);}
static void genet_irq(void){
    unsigned pending=gen_get(0x200)&EVENTS;
    gen_set(0x208,pending);
    net.event|=pending;
}
static void genet_ring(unsigned base,uint8_t mem[][FRAME]){
    for(unsigned i=0;i<COUNT;i++){
        gen_set(base+i*12,0);
        gen_set(base+i*12+4,(uintptr_t)mem[i]);
        gen_set(base+i*12+8,0);
    }
    unsigned ring=base+RING;
    for(unsigned j=0;j<=0x30;j+=4)gen_set(ring+j,0);
    gen_set(ring+0x10,COUNT<<16|FRAME);
    gen_set(ring+0x1c,COUNT*3-1);
    gen_set(ring+0x24,1);
    if(base==RX)gen_set(ring+0x28,(5u<<16)|16);
    gen_set(base+CFG+12,8);
    gen_set(base+CFG,1u<<16);
    gen_set(base+CFG+4,(1u<<17)|1);
}
static void genet_start(void){
    if(hw.phy>=32||!hw.genet||!hw.genet_irq||!hw.gic||!hw.cpu)return;
    if(((gen_get(0)>>24)&15)!=6||(gen_get(RX+CFG+4)&1)||(gen_get(TX+CFG+4)&1))return;
    memcpy(mac,hw.mac,6);
    if(!get32(mac)&&!be16(mac+4)){
        put32(mac,gen_get(0x80c));put16(mac+4,gen_get(0x810));
    }
    if((mac[0]&1)||(!get32(mac)&&!be16(mac+4)))return;
    gen_set(0x210,~0u);gen_set(0x250,~0u);
    gen_set(0x208,~0u);gen_set(0x248,~0u);
    gen_set(0x808,0);gen_set(4,3);
    gen_set(0x80c,get32(mac));gen_set(0x810,be16(mac+4));
    gen_set(0x814,1536);
    gen_set(0x300,3);gen_set(0x600,1);
    gen_set(0x8c,(gen_get(0x8c)&~0x10020u)|0x50);
    for(unsigned i=0;i<COUNT;i++)
        for(unsigned j=0;j<FRAME;j+=64)__asm__ volatile("dc civac,%0"::"r"(rx_mem[i]+j):"memory");
    __asm__ volatile("dsb sy":::"memory");
    genet_ring(RX,rx_mem);genet_ring(TX,tx_mem);
    gic_enable(hw.genet_irq);
    gen_set(0x214,EVENTS);
    for(unsigned i=0;i<pi_count;i++)if(pi_device[i].base==hw.genet)pi_device[i].driver="GENET";
    // Inspect a link that was already established before interrupts were enabled.
    net.active=1;net.event|=UP;
    pi_log("GENET ready\n");
}
static uint8_t *tx_slot(void){return tx_mem[net.producer%COUNT]+STATUS;}
static uint8_t *tx_buffer(void){
    return (uint16_t)(net.producer-gen_get(TX+RING+8))>=COUNT?NULL:tx_slot();
}
static int send(size_t n){
    unsigned i=net.producer%COUNT;
    if(n>1514||!n)return 0;
    uint8_t *p=tx_mem[i];
    if(n<60){zero(p+STATUS+n,60-n);n=60;}
    n+=STATUS;
    for(unsigned j=0;j<n;j+=64)__asm__ volatile("dc cvac,%0"::"r"(p+j):"memory");
    __asm__ volatile("dsb sy":::"memory");
    gen_set(TX+i*12,(n<<16)|0x6000|(63u<<7)|64);
    gen_set(TX+RING+12,++net.producer);
    return 1;
}
static inline UINT32 lease_id(UINT64 now){return rng_transaction((UINT32)now);}
#include "network/lease.h"
static void phy_read(unsigned reg){
    net.reg=reg;
    gen_set(0xe14,0x28000000|(hw.phy<<21)|(reg<<16));
}
// Read both ends of the negotiated link. Prefer full duplex and the
// fastest common mode. An unsupported result leaves the MAC disabled.
static int negotiated(void){
    unsigned reply=gen_get(0xe14),reg=net.reg;
    net.reg=0;
    if(reply&0x30000000)return 0;
    if(reg==1){
        // BMSR link status latches low. Read once more to clear a stale loss.
        if((reply&0x24)==0x24)phy_read(9);
        else if(!net.latched){net.latched=1;phy_read(1);}
        return 0;
    }
    if(reg==9||reg==4){
        net.advertised=reply&65535;phy_read(reg+1);return 0;
    }
    int mode=-1;
    if(reg==10){
        unsigned common=(reply>>2)&net.advertised;
        if(!(common&0x300)){phy_read(4);return 0;}
        mode=common&0x200?5:4;
    }else if(reg==5){
        unsigned common=reply&net.advertised;
        mode=common&256?3:common&128?2:common&64?1:common&32?0:-1;
    }
    if(mode<0)return 0;
    net.mbps=mode>=4?1000:mode>=2?100:10;
    gen_set(0x808,3u|((mode>>1)<<2)|(mode&1?0:1u<<10));
    return 1;
}
static void genet_step(void){
    if(!net.active||(!net.event&&(!net.due||pi_ticks()<net.due)))return;
    __asm__ volatile("msr daifset,#2":::"memory");
    unsigned event=net.event;net.event=0;
    __asm__ volatile("msr daifclr,#2; isb":::"memory");
    uint64_t now=pi_ticks();
    if(event&(UP|DOWN)){
        pi_link_lost();forget_lease();net.due=0;net.reg=0;net.mbps=0;
        gen_set(0x808,0);
        if(event&UP){net.latched=0;phy_read(1);}
        else pi_log("Ethernet link down\n");
    }else if((event&MDIO)&&net.reg&&negotiated())net.due=now;
    if(net.due&&now>=net.due){
        if(wired.phase==NET_ONLINE){pi_link_lost();forget_lease();}
        dhcp_step(now,NULL,0);
        net.due=wired.deadline;
    }
    uint16_t ready=gen_get(RX+RING+8);
    for(unsigned k=0;k<COUNT&&net.consumer!=ready;k++){
        uint8_t *p=rx_mem[net.consumer%COUNT];
        for(unsigned j=0;j<FRAME;j+=64)__asm__ volatile("dc ivac,%0"::"r"(p+j):"memory");
        __asm__ volatile("dsb sy":::"memory");
        uint32_t status;memcpy(&status,p,4);
        unsigned n=(status>>16)&4095;
        if((status&0x601f)==0x6000&&n>=STATUS+PAD+14&&n<=STATUS+PAD+1514){
            n-=STATUS+PAD;p+=STATUS+PAD;
            if(wired.phase==NET_ONLINE){
                size_t bytes=pi_ip_input(p,n)?0:respond(p,n);
                uint8_t *tx=bytes?tx_buffer():NULL;
                if(tx){cp(tx,p,bytes);send(bytes);}
                // ARP/echo rewrites the header in place. Discard it before
                // returning the slot so eviction cannot overwrite a new frame.
                if(bytes)__asm__ volatile("dc ivac,%0"::"r"(p):"memory");
            }else if(wired.phase!=NET_LINK){
                dhcp_step(now,p,n);
                net.due=wired.deadline;
                if(wired.phase==NET_ONLINE){
                    net.due=now+hz*(wired.lease/2);
                    pi_log("Ethernet DHCP bound\n");
                }
            }
        }
        __asm__ volatile("dsb sy":::"memory");
        gen_set(RX+RING+12,++net.consumer);
    }
    int up=wired.phase==NET_ONLINE;
    pi_network(wired.phase,up?wired.addr:0,net.mbps);
}
