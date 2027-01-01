// ISO endpoints start on a host frame, then keep one resource across
// intervals. Never restart the endpoint on each packet or on a timer.
static unsigned d3_iso_frame(unsigned event,unsigned interval){
    unsigned step=1u<<(interval-1);
    unsigned micro=d3f.port.high||d3f.port.super;
    if(micro){
        // XferNotReady supplies 16 bits. DSTS updates the lower 14 if
        // the first buffer arrived after the token, including rollover.
        unsigned now=d3_read(D3_STATUS)>>3&0x3fff;
        event+=(now-event)&0x3fff;
    }
    unsigned lead=micro?4:1;
    return (event+lead+step-1)&~(step-1)&65535;
}
static void d3_iso_arm(unsigned i,unsigned n){
    D3Stream *s=&d3.stream[i];
    unsigned start=!d3.index[n],before=s->used;
    if(start&&!s->token)return;
    if(start){
        uintptr_t base=(uintptr_t)s->trb;
        s->trb[D3_DEPTH]=(D3Trb){base,base>>32,0,0x81}; // permanent link
    }
    UsbDeviceEndpoint *ep=&d3f.ep[i];
    UsbTransfer *r=s->tail?s->tail->next:d3f.queue[i].head;
    while(s->used<D3_DEPTH&&(r||!s->used)){
        uintptr_t p=(uintptr_t)(r?r->data:ep->data);
        unsigned len=r?r->bytes:d3.direct[i];
        unsigned multi=d3f.port.high?(len>ep->size)+(len>2u*ep->size):0;
        unsigned j=(s->head+s->used)%D3_DEPTH;
        volatile D3Trb *t=&s->trb[j];
        // One request per service interval. Publish HWO last because an
        // already running controller can prefetch the next TRB at any time.
        t->lo=p;t->hi=p>>32;t->size=len|(multi<<24);
        s->used++;s->tail=r;
        dma_publish32(&t->control,0xc61|(n&1?0:8)); // ISO_FIRST, IOC, IMI, CSP on OUT
        if(!r)break;
        r=r->next;
    }
    if(before==s->used)return;
    if(start){
        unsigned frame=d3_iso_frame(s->frame,ep->interval);
        uintptr_t base=(uintptr_t)s->trb;
        s->token=0;
        d3_command(n,D3_START|(frame<<16),base>>32,base);
    }else d3_command(n,D3_UPDATE|((unsigned)d3.index[n]<<16),0,0);
}
static void d3_iso_event(unsigned n,unsigned kind,unsigned status,unsigned frame){
    unsigned i=d3_slot(n),bit=1u<<i;
    if(!(d3.active&bit)||((d3.stop|d3.drain)&bit))return;
    D3Stream *s=&d3.stream[i];
    if(kind==3){
        if(!d3.index[n]&&!(d3.cmd==D3_START&&n==d3.phys)){
            s->frame=frame;s->token=1;
            if(d3f.ep[i].busy)d3.ready|=bit;
        }
        return;
    }
    if(!d3.index[n]||(kind!=1&&kind!=2))return;
    volatile D3Trb *t=&s->trb[s->head];
    UsbTransfer *r=d3f.queue[i].head;
    unsigned len=r?r->bytes:d3.direct[i];
    unsigned residual=t->size&0xffffff;
    // A ring has no last TRB. Unexpected termination or a missed service
    // interval fails the head and cancels followers only after hardware stops.
    if(kind==1||!s->used||(status&9)||(t->control&1)||(t->size>>28)||
       residual>len||len-residual>d3f.ep[i].payload){
        if(kind==1)d3.index[n]=0;
        d3.stop|=bit;d3.errors|=bit;
        return;
    }
    s->head=(s->head+1)%D3_DEPTH;
    if(!--s->used){
        s->tail=NULL;
        if(!r||!r->next)d3.drain|=bit;
    }
    d3_retire(i,USB_DEV_COMPLETE,len-residual);
}
