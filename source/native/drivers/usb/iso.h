// One page per active direction. Size the slices from the endpoint's service
// payload. The xHCI ring position maps directly back to an outstanding slice.
enum { ISO_PAGE=4096, ISO_ALIGNMENT=64, ISO_SLICES=ISO_PAGE/ISO_ALIGNMENT };
_Static_assert((unsigned)ISO_SLICES<=X_STREAM_SLICES,"ISO page exceeds stream index");
typedef struct {
    XRing *ring;
    UINT8 *dma;
    UINT16 length[ISO_SLICES];
    XStream stream;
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
    int mixed=s->cls==USB_STORAGE||s->protocol;
    if(mixed){
        if(usb_host_dci(s,ep))return 0;
        if(!s->extra)s->extra=xpage(NULL,1);
        if(!s->extra)return 0;
        ring=s->extra+ep;
        other=usb_host_keep(s);
    }
    if(!q->dma)q->dma=xpage(s->host,1);
    if(!q->dma||!xring(s->host,ring))return 0;
    if(mixed)s->extra_mask|=1u<<ep;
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
    int mixed=s->extra_mask&(1u<<q->ep);
    xcontext(s,mixed?usb_host_keep(s):other,q->ep);
    if(!xcommit_endpoints(s))goto failed;
    channel_quiesce(&q->ring->channel);
    q->configured=0;
    if(mixed)usb_host_release(s,q->ring);
    else q->ring->ep=q->ring->kind=0;
    zero(q->dma,ISO_PAGE);
    return 1;
failed:
    q->fault=1;return 0;
}
static void iso_post(IsoPipe *q,unsigned i,unsigned bytes){
    if(i>=q->depth||bytes>q->packet||!q->configured||q->fault)return;
    if(usb_stream_post(q->ring,&q->stream,i,iso_buffer(q,i),bytes))q->length[i]=bytes;
}
static inline EngineChannel *iso_channel(IsoPipe *q){return &q->ring->channel;}
static int iso_arm(XSlot *s,IsoPipe *q){
    EngineChannel *c=iso_channel(q);
    if(!channel_live(c)||!channel_arm(c,channel_deadline(ticks(),ticks_ms(250))))return 0;
    xkick(s,q->ep);
    return 1;
}
enum { ISO_XRUN=-3 };
static int iso_complete(XSlot *s,IsoPipe *q,UINT64 ptr,unsigned result,unsigned left,unsigned *bytes){
    if(!q->configured)return -1;
    // An empty ring reports no completed TD. Its pointer may have been reused.
    if(result==14||result==15){
        if(result!=14+(q->ep&1))return -1;
        if(channel_live(iso_channel(q)))xkick(s,q->ep);
        return ISO_XRUN;
    }
    int i=usb_stream_retire(q->ring,&q->stream,ptr);
    if(i<0)return -1;
    int actual=usb_host_actual(result,left,q->length[i],q->ep&1);
    if(actual<0)return -2;
    *bytes=actual;return i;
}
