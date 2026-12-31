// Virtio 1.2 sections 2.7, 4.1 and 5.1. Split rings. Each buffer includes a 12-byte virtio_net_hdr.
// Keep CPU cursors and packet pointers out of the device's used ring.
enum { VNET_HEADER=12, VNET_DATA_VALID=2 };
typedef struct { UINT64 addr; UINT32 bytes; UINT16 flags,next; } VDesc;
typedef struct { UINT32 id,bytes; } VUsed;
typedef struct {
    VDesc desc[NR];
    UINT16 flags,avail,ids[NR];
    volatile UINT16 device_flags,used;
    volatile VUsed done[NR];
} VRing;
typedef struct {
    VRing *mem;
    volatile UINT16 *notify;
    UINT16 head,tail;
} VQueue;
typedef struct VCommon VCommon;
static struct {
    VQueue rx,tx;
    volatile VCommon *common;
    volatile UINT8 *config;
    int failed;
} virt;
static inline int vq_ready(VQueue *q){return q->head!=q->mem->used;}
static void vq_post(VQueue *q,unsigned id,UINT8 *p,unsigned bytes,int rx){
    VRing *v=q->mem;
    v->desc[id]=(VDesc){(UINTN)(p-VNET_HEADER),bytes+VNET_HEADER,rx?2:0,0};
    v->ids[q->tail%(rx?NR:NT)]=id;
    dma_release();
    v->avail=++q->tail;
}
static void vq_notify(VQueue *q,unsigned index){
    fence();
    *q->notify=index;
}
// Consume one device completion. Never follow a device-written pointer.
static int vq_pop(VQueue *q,unsigned count,VUsed *entry){
    UINT16 ready=q->mem->used-q->head;
    if(!ready)return 0;
    if(ready>count){virt.failed=1;return 0;}
    dma_acquire();
    *entry=q->mem->done[q->head++%count];
    if(entry->id<count)return 1;
    virt.failed=1;
    return 0;
}
static void vnet_reclaim(void){
    VUsed e;
    for(unsigned i=0;i<NT&&vq_pop(&virt.tx,NT,&e);i++){
        if(!(ring->t[e.id].flags&OWN)||!channel_retire(&eth_tx,channel_ticket(&eth_tx))){
            virt.failed=1;return;
        }
        ring->t[e.id].flags=0;
    }
}
static UINTN vnet_receive(UINT8 **packet){
    VUsed e;
    if(virt.failed||!channel_live(&eth_rx)||!vq_pop(&virt.rx,NR,&e))return 0;
    rd=e.id;
    UINT8 *p=ring->in[rd];
    // Some vhost backends report DATA_VALID even without guest checksum offload.
    // Ignore only that hint. Software still checks the packet.
    const UINT8 *h=p-VNET_HEADER;
    if(e.bytes<VNET_HEADER+14||e.bytes>VNET_HEADER+1514||(h[0]&~VNET_DATA_VALID)||h[1]){
        dropped++;
        vq_post(&virt.rx,rd,p,RX_BYTES,1);
        vq_notify(&virt.rx,0);
        return 0;
    }
    UINT32 ticket=channel_ticket(&eth_rx);
    if(!channel_retire(&eth_rx,ticket)){virt.failed=1;return 0;}
    frames++;rx_held=ticket;
    *packet=p;
    return e.bytes-VNET_HEADER;
}
