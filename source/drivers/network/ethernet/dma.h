#include "../../../core/dma.h"
typedef struct {volatile UINT32 flags;UINT32 aux;UINT64 buf;} Desc;
#define NR 256
#define RX_BYTES 1522
#define NT 8
// Each slot stays in one physical page and owns complete cache lines.
// Software retains its own pointers. Never dereference a device-written address.
typedef struct {
    Desc r[NR],t[NT];
    UINT8 *in[NR],*out[NT];
    UINT8 reserved[8192-(sizeof(Desc)+sizeof(UINT8 *))*(NR+NT)];
    UINT8 slots[NR+NT][2048];
} Area;
_Static_assert(sizeof(Desc)==16 && sizeof(Area)%4096==0,"ring alignment");
_Static_assert(256+RX_BYTES<=2048 && 2048%CACHE_LINE==0,"DMA payload bounds");
static Area *ring;
// One generation per hardware queue. OWN and the ordered cursors identify
// the slot, so no second descriptor table or per-packet allocation is needed.
static EngineChannel eth_rx,eth_tx;
static UINT32 bar;
static unsigned rd,wr,frames,dropped,overflows,sent;
static unsigned rx_held,swaps,tx_busy;
#define R8(n) (*(volatile UINT8 *)((UINTN)bar+(n)))
#define R16(n) (*(volatile UINT16 *)((UINTN)bar+(n)))
#define R32(n) (*(volatile UINT32 *)((UINTN)bar+(n)))
#define OWN 0x80000000u
#define END 0x40000000u
#define SINGLE 0x30000000u
#include "virtqueue.h"
#ifdef ETH_DMA_UNCACHED
static inline void sync_payload(UINT8 *p,unsigned bytes){(void)p;(void)bytes;}
#else
static unsigned dma_coherent,flush_lines;
static int cache_supported(void){
    unsigned a=1,b,c,d;
    __asm__ volatile("cpuid":"+a"(a),"=b"(b),"=c"(c),"=d"(d));
    return (d&(1u<<19)) && ((b>>8)&255)*8==CACHE_LINE;
}
// Explicit payload maintenance remains for unverified platforms. Ownership
// barriers are required even when CPU and device share a coherent view.
static void sync_payload(UINT8 *p,unsigned bytes){
    if(dma_coherent)return;
    fence();
    for(unsigned j=0;j<bytes;j+=CACHE_LINE)
        __asm__ volatile("clflush (%0)"::"r"(p+j):"memory");
    fence();
    flush_lines+=(bytes+CACHE_LINE-1)/CACHE_LINE;
}
#endif
static inline void tx_kick(void){
#ifdef RTL8125_TX
    dma_release();
    R16(0x90)=1;
#else
    dma_publish8(&R8(0x38),0x40);
#endif
}
static void recycle(unsigned i){
    if(virt.common){vq_post(&virt.rx,i,ring->in[i],RX_BYTES,1);return;}
    Desc *d=&ring->r[i];
    sync_payload(ring->in[i],RX_BYTES);
    d->buf=(UINTN)ring->in[i];d->aux=0;
    dma_publish32(&d->flags,OWN|(i==NR-1?END:0)|RX_BYTES);
}
static void ring_cancel(void){
    channel_cancel(&eth_rx,channel_ticket(&eth_rx));
    channel_cancel(&eth_tx,channel_ticket(&eth_tx));
}
// Only after controller reset with bus mastering off. A PHY link change
// leaves the same DMA rings, borrowed buffers and generation intact.
static void ring_init(void){
    channel_quiesce(&eth_tx);
    channel_quiesce(&eth_rx);
    UINT32 ticket=channel_begin(&eth_rx,0);
    channel_post_n(&eth_rx,ticket,NR-1);
    rd=wr=rx_held=0;
    for(unsigned i=0;i<NR;i++){
        ring->in[i]=ring->slots[i]+256;
        recycle(i);
    }
    for(unsigned i=0;i<NT;i++){
        ring->out[i]=ring->slots[NR+i]+256;
        ring->t[i].flags=i==NT-1?END:0;
    }
    fence();
}
// Retire the contiguous completed prefix only. A close burst can lose
// TxPoll on the 8168. Like r8168/r8169, ring it again only if the queue
// advanced and still has work. No waiting for a descriptor to change.
static void tx_reclaim(void){
    if(!channel_live(&eth_tx))return;
    if(virt.common){vnet_reclaim();return;}
    unsigned pending=channel_pending(&eth_tx),left=pending;
    while(left&&!(ring->t[(wr+NT-left)%NT].flags&OWN))left--;
    if(left<pending&&channel_retire_n(&eth_tx,channel_ticket(&eth_tx),pending-left)&&left)
        tx_kick();
}
static UINT8 *tx_buffer(void){
    if(virt.common){if(virt.failed)return NULL;vnet_reclaim();}
    if(ring->t[wr].flags&OWN){tx_busy++;return NULL;}
    if(!channel_live(&eth_rx))return NULL;
    // Acquire a returned descriptor. send() publishes the new contents.
    dma_acquire();
    // The completion may be visible before the interrupt status.
    if(channel_pending(&eth_tx)==NT)tx_reclaim();
    return ring->out[wr];
}
// The queue owner publishes the same slot it obtained from tx_buffer().
static int send(UINTN n){
    Desc *d=&ring->t[wr];
    if(!n||n>1514||(d->flags&OWN)||!channel_live(&eth_rx)||channel_pending(&eth_tx)>=NT)return 0;
    if(!channel_enqueue(&eth_tx))return 0;
    UINT8 *p=ring->out[wr];
    if(n<60){zero(p+n,60-n);n=60;}
    if(virt.common){
        zero(p-VNET_HEADER,VNET_HEADER);
        d->flags=OWN;
        vq_post(&virt.tx,wr,p,n,0);
        vq_notify(&virt.tx,1);
    }else{
        sync_payload(p,n);
        d->aux=0;d->buf=(UINTN)p;
        dma_publish32(&d->flags,OWN|SINGLE|(wr==NT-1?END:0)|n);
        tx_kick();
    }
    wr=(wr+1)%NT;sent++;return 1;
}
static int send_reply(UINTN n){
    if(!rx_held||!n||n>1514)return 0;
    UINT8 *spare=tx_buffer();
    if(!spare)return 0;
    // ARP and echo replies reuse the received payload. RX gets the free
    // transmit buffer before its descriptor goes back to the controller.
    ring->out[wr]=ring->in[rd];ring->in[rd]=spare;
    swaps++;
    return send(n);
}
static void release_rx(void){
    if(!rx_held)return;
    if(channel_post(&eth_rx,rx_held))recycle(rd);
    if(virt.common)vq_notify(&virt.rx,0);
    rd=(rd+1)%NR;rx_held=0;
}
// A successful receive borrows one buffer until release_rx(). The IRQ
// handler never advances the ring or hands a borrowed slot to the device.
static UINTN receive(UINT8 **packet){
    *packet=NULL;
    if(rx_held)return 0;
    if(virt.common)return vnet_receive(packet);
    UINT32 status=ring->r[rd].flags;
    if((status&OWN)||!channel_live(&eth_rx))return 0;
    dma_acquire();
    UINT32 ticket=channel_ticket(&eth_rx);
    if(!channel_retire(&eth_rx,ticket))return 0;
    frames++;rx_held=ticket;
    UINTN size=status&0x3fff;
    if((status&(SINGLE|0x00200000))!=SINGLE||size<18||size>1518){
        dropped++;release_rx();return 0;
    }
    size-=4;
    *packet=ring->in[rd];
    sync_payload(*packet,size);
    return size;
}
