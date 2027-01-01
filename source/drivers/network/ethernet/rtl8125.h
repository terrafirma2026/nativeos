// RTL8125B, standard 16-byte descriptors, queue 0 and legacy INTA.
// Keep a negotiated link intact. Never take over a running MAC.
#include "platform/types.h"
#include "network/wire.h"
#include "core/dma.h"
#include "core/memory/lines.h"
static inline void fence(void){dma_release();}
#define ETH_DMA_UNCACHED
#define RTL8125_TX
#include "dma.h"
#undef RTL8125_TX
#undef ETH_DMA_UNCACHED

enum { RTL_LINK=32,RTL_FAULT=0x8000,RTL_EVENTS=RTL_FAULT|63 };
typedef struct {
    uintptr_t base;
    Area *area;
    unsigned irq,slot;
    uint64_t due;
    unsigned event;
    uint16_t control,advertise,mbps;
    uint8_t phase,writing,prepared;
} RtlPort;
static struct {
    RtlPort ports[2],*active;
    unsigned count,mbps;
    uint64_t due;
    void *(*allocate)(uint32_t,unsigned);
} net;
static uint8_t *tx_slot(void){return ring->out[wr];}
const char *arm_link_name(void){return "RTL8125B";}
#include "arm.h"

static unsigned rtl_speed(const RtlPort *port){
    unsigned s=*(volatile uint16_t *)(port->base+0x6c);
    if(!(s&2)||s==65535)return 0;
    return s&1024?2500:s&16?1000:s&8?100:10;
}
#include "rtl8125_phy.h"
static int rtl_irq(unsigned irq){
    for(unsigned i=0;i<net.count;i++){
        RtlPort *p=net.ports+i;
        if(!p->irq||irq!=p->irq)continue;
        unsigned status=read32(p->base+0x3c);
        if(status){
            write32(p->base+0x3c,status);
            __atomic_fetch_or(&p->event,status&RTL_EVENTS,__ATOMIC_RELEASE);
        }
        return 1;
    }
    return 0;
}
static int rtl_pending(void){
    for(unsigned i=0;i<net.count;i++)
        if(__atomic_load_n(&net.ports[i].event,__ATOMIC_ACQUIRE))return 1;
    return 0;
}
static uint64_t rtl_deadline(uint64_t due){
    for(unsigned i=0;i<net.count;i++){
        uint64_t next=net.ports[i].due;
        if(next&&next<due)due=next;
    }
    return due;
}
static void rtl_reset(RtlPort *p,uint64_t now){
    write32(p->base+0x38,0);
    *(volatile uint8_t *)(p->base+0x37)=16;
    p->phase=p->writing=p->mbps=0;
    p->due=channel_deadline(now,(hz+99)/100);
}
static int rtl_attach(uintptr_t base,unsigned irq,unsigned slot){
    if(!base||base>UINT32_MAX-0x4fff||!irq||net.count==sizeof net.ports/sizeof *net.ports||
       ((read32(base+0x40)>>20)&0x7cf)!=0x641||
       (*(volatile uint8_t *)(base+0x37)&0x1c))return 0;
    unsigned lo=read32(base),hi=read32(base+4)&65535;
    if((lo&1)||!(lo|hi)||!gic_route(irq,1))return 0;
    RtlPort *p=&net.ports[net.count++];
    *p=(RtlPort){.base=base,.irq=irq,.slot=slot};
    rtl_reset(p,arm_ticks());
    return 1;
}
static int rtl_activate(RtlPort *p,uint64_t now){
    if(!p->area)p->area=net.allocate(p->slot,sizeof(Area)/4096);
    if(!dma_span32(p->area,sizeof(Area))||!arm_dma_window(p->area,sizeof(Area)))return 0;
    bar=p->base;
    for(unsigned j=0;j<6;j++)mac[j]=R8(j);
    if((mac[0]&1)||(!get32(mac)&&!be16(mac+4)))return 0;
    ring=p->area;
    ring_init();
    R8(0x50)=0xc0;
    R32(0x4500)=0;R16(0x4800)=0;
    R32(0x24)=0;R32(0x20)=(uintptr_t)ring->t;
    R32(0xe8)=0;R32(0xe4)=(uintptr_t)ring->r;
    R16(0xda)=RX_BYTES;
    R8(0x50)=0;
    dma_publish8(&R8(0x37),12);
    if((R8(0x37)&0x1c)!=12){
        R8(0x37)=16;
        ring_cancel(); // keep this port's pages reserved
        return 0;
    }
    R32(0x40)=0x03000780; // auto FIFO, unlimited burst
    R32(0x44)=0x40000f0a; // 8-descriptor fetch, pause slot, unicast and broadcast
    net.active=p;net.mbps=p->mbps;net.due=now;
    forget_lease();
    R32(0x38)=RTL_EVENTS;
    return 1;
}
static void rtl_disable(RtlPort *p){
    write32(p->base+0x38,0);
    gic_route(p->irq,0);
    arm_device[p->slot].driver=NULL;
    p->irq=0;p->due=0;p->mbps=0;
    __atomic_store_n(&p->event,0,__ATOMIC_RELEASE);
}
static void rtl_step(void){
    if(!net.count||!net.allocate)return;
    uint64_t now=arm_ticks();
    if(!rtl_pending()&&rtl_deadline(net.due?net.due:UINT64_MAX)>now)return;
    unsigned events=0;
    for(unsigned i=0;i<net.count;i++){
        RtlPort *p=net.ports+i;
        if(!p->irq)continue;
        unsigned event=__atomic_exchange_n(&p->event,0,__ATOMIC_ACQUIRE);
        if(p->due){
            if(now<p->due)continue;
            int ready=rtl_start_port(p);
            if(ready<0){rtl_disable(p);continue;}
            if(!ready)continue;
            p->prepared=1;p->due=0;
            write32(p->base+0x3c,~0u);
            write32(p->base+0x38,RTL_LINK);
            arm_device[p->slot].driver="RTL8125B";
            event=RTL_LINK;
        }
        if(event&RTL_LINK)p->mbps=rtl_speed(p);
        if(p!=net.active)continue;
        if(!p->mbps||(event&RTL_FAULT)){
            arm_link_down();
            ring_cancel();
            net.active=NULL;
            rtl_reset(p,now);
        }else{
            net.mbps=p->mbps;
            events=event;
        }
    }
    if(!net.active){
        for(unsigned i=0;i<net.count;i++){
            RtlPort *p=net.ports+i;
            if(!p->mbps)continue;
            if(rtl_activate(p,now))break;
            rtl_disable(p);
        }
        if(!net.active){
            forget_lease();
            unsigned ready=0;
            for(unsigned i=0;i<net.count;i++)ready|=net.ports[i].irq;
            if(!ready)wired.phase=NET_ABSENT;
            arm_link_status();
            return;
        }
    }
    if(events&16)overflows++;
    if(events&12)tx_reclaim();
    arm_lease_timer(now);
    if(events&19){
        unsigned budget=32;
        do{
            if(ring->r[rd].flags&OWN)break;
            uint8_t *p;
            unsigned n=receive(&p);
            if(n){
                unsigned bytes=arm_frame(p,n,now);
                if(bytes)send_reply(bytes);
                release_rx();
            }
        }while(--budget);
        if(!budget&&!(ring->r[rd].flags&OWN))
            __atomic_fetch_or(&net.active->event,1,__ATOMIC_RELEASE);
    }
    arm_link_status();
}

void board_net_start(void *(*allocate)(uint32_t,unsigned)){
    net.allocate=allocate;
    if(net.count)rng_start();
    arm_network(net.count?NET_LINK:NET_ABSENT,0,0);
}
