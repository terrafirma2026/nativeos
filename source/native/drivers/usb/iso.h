// One page per active direction. Size the slices from the endpoint's service
// payload. The xHCI ring position maps directly back to an outstanding slice.
enum { ISO_PAGE=4096, ISO_ALIGNMENT=64, ISO_SLICES=ISO_PAGE/ISO_ALIGNMENT };
_Static_assert(X_RING_DATA<=255&&ISO_SLICES<=255,"ISO indices must fit a byte");
typedef struct {
    XRing *ring;
    UINT8 *dma;
    UINT16 length[ISO_SLICES];
    UINT8 posted[ISO_SLICES]; // ring index + 1, zero means available
    UINT8 slice[X_RING_DATA];
    unsigned ep,configured,fault,stride,depth,packet;
} IsoPipe;
static void iso_layout(IsoPipe *q,unsigned packet){
    q->packet=packet;
    q->stride=(packet+ISO_ALIGNMENT-1)&~(ISO_ALIGNMENT-1);
    q->depth=ISO_PAGE/q->stride;
}
static inline UINT8 *iso_buffer(IsoPipe *q,unsigned i){return q->dma+i*q->stride;}
static int iso_open(XSlot *s,IsoPipe *q,unsigned ep,unsigned packet,unsigned interval,unsigned other){
    if(s->retiring||q->fault||q->configured||ep<2||ep>31||packet>1024||!packet||interval>15)return 0;
    XRing *ring=ep&1?&s->rx:&s->tx;
    if(!xring(s->host,ring))return 0;
    if(!q->dma)q->dma=xpage(s->host,1);
    if(!q->dma)return 0;
    *q=(IsoPipe){.ring=ring,.dma=q->dma,.ep=ep};
    iso_layout(q,packet);
    xcontext(s,other,0);
    xendpoint(s,ring,ep,ep&1?X_ISO_IN:X_ISO_OUT,packet,interval);
    if(!xcommit_endpoints(s)){
        // A timed out command may have taken effect. Pin its storage.
        q->fault=1;return 0;
    }
    q->configured=1;
    return !s->retiring;
}
static int iso_close(XSlot *s,IsoPipe *q,unsigned other){
    if(!q->configured)return !q->fault;
    if(s->retiring)return 0;
    xcancel(q->ring);
    if(!xstop_endpoint(s,q->ring)||s->retiring)goto failed;
    xcontext(s,other,q->ep);
    if(!xcommit_endpoints(s))goto failed;
    channel_quiesce(&q->ring->channel);
    q->configured=0;
    q->ring->ep=q->ring->kind=0;
    zero(q->dma,ISO_PAGE);
    return 1;
failed:
    q->fault=1;return 0;
}
static void iso_post(IsoPipe *q,unsigned i,unsigned bytes){
    if(i>=q->depth||bytes>q->packet||q->posted[i]||!q->configured||q->fault)return;
    unsigned tail=q->ring->tail;
    if(!usb_host_post(q->ring,USB_PIPE_ISO,q->ep&1,iso_buffer(q,i),bytes,0))return;
    q->length[i]=bytes;q->posted[i]=tail+1;q->slice[tail]=i;
}
static int iso_complete(IsoPipe *q,UINT64 ptr,unsigned result,unsigned left,unsigned *bytes){
    if(!ptr||!q->configured)return -1;
    UINT64 offset=ptr-(UINTN)q->ring->p;
    if(offset>=X_RING_DATA*sizeof(XTrb)||offset%sizeof(XTrb))return -1;
    unsigned slot=offset/sizeof(XTrb),i=q->slice[slot];
    if(i>=q->depth||q->posted[i]!=slot+1)return -1;
    EngineChannel *c=&q->ring->channel;
    if(!channel_retire(c,channel_ticket(c)))return -1;
    q->posted[i]=0;
    int actual=usb_host_actual(result,left,q->length[i],q->ep&1);
    if(actual<0)return -2;
    *bytes=actual;return (int)i;
}
