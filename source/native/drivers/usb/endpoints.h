// EP0 requests have one producer for both parked controls and
// asynchronous keyboard LEDs. The caller owns the data until completion.
static UINT64 xcontrol_post(XSlot *s,unsigned req,unsigned val,unsigned index,UINT8 *data,unsigned len){
    if(s->retiring||!channel_begin(&s->ep0.channel,channel_deadline(ticks(),ticks_ms(500))))return 0;
    s->ep0.stages=len?3:2;
    UINT64 setup=req|((UINT64)val<<16)|((UINT64)index<<32)|((UINT64)len<<48);
    unsigned input=len&&(req&128);
    unsigned transfer=len?(input?3u:2u):0;
    xpush(&s->ep0,setup,8,(2<<10)|64|(transfer<<16));
    if(len)xpush(&s->ep0,(UINTN)data,len,(3<<10)|(input<<16)|(input<<2));
    UINT64 status=xpush(&s->ep0,0,0,(4<<10)|32|(input?0:1<<16));
    xkick(s,1);
    return status;
}
static int xcontrol(XSlot *s,unsigned req,unsigned val,unsigned index,UINT8 *data,unsigned len,unsigned *left){
    UINT64 status=xcontrol_post(s,req,val,index,data,len);
    if(!status)return 0;
    unsigned code=xtransfer(s,&s->ep0,1,status,left);
    if(!code||code==1)return code==1;
    // A halted control pipe may still contain a data or status stage.
    // Clear Halt and skip the remaining stages before admitting another.
    XRing *r=&s->ep0;
    if(!xstop_endpoint(s,r)||!xskip(s,r))
        retire_branch(s->host,s->port,s->route);
    s->host->code=code;
    return 0;
}
static int xctrl(XSlot *s,unsigned req,unsigned val,unsigned index,unsigned len){
    return xcontrol(s,req,val,index,s->data,len,NULL);
}
enum { X_ISO_OUT=1,X_BULK_OUT=2,X_INTERRUPT_OUT=3,X_CONTROL=4,X_ISO_IN=5,X_BULK_IN=6,X_INTERRUPT_IN=7 };
// The slot context tracks the highest enabled endpoint. EP0 (DCI 1)
// always remains present. A duplex stream can keep its opposite direction
// enabled without adding that endpoint again or resetting its ring.
static UINT32 *xcontext(XSlot *s,unsigned keep,unsigned drop){
    zero(s->input,4096);
    UINT32 *ctl=(void *)s->input,*slot=(void *)(s->input+s->host->stride);
    ctl[0]=drop?1u<<drop:0;
    unsigned others=s->extra_mask&~ctl[0];
    if(others){
        unsigned high=31u-__builtin_clz(others);
        if(high>keep)keep=high;
    }
    ctl[1]=1;
    slot[0]=s->route|(s->speed<<20)|((keep?keep:1u)<<27);
    slot[1]=s->port<<16;slot[2]=s->tt;
    return slot;
}
static void xendpoint_plan(XSlot *s,XRing *r,unsigned ep,unsigned type,UsbEndpointPlan plan){
    unsigned bytes=plan.packet,burst=plan.burst,payload=plan.payload;
    r->ep=ep;r->payload=payload;r->packet=bytes;r->burst=burst;r->superspeed=s->speed>=4;
    r->kind=type&3; // xHCI data endpoint type matches USB bmAttributes[1:0]
    unsigned stride=s->host->stride;
    UINT32 *ctl=(void *)s->input,*slot=(void *)(s->input+stride);
    UINT32 *ctx=(void *)(s->input+stride*(ep+1));
    ctl[1]|=1u<<ep;
    if(ep>(slot[0]>>27))slot[0]=(slot[0]&0x07ffffffu)|(ep<<27);
    int iso=type==X_ISO_OUT||type==X_ISO_IN;
    unsigned periodic=iso||r->kind==USB_PIPE_INTERRUPT;
    ctx[0]=(plan.interval<<16)|(plan.mult<<8);
    ctx[1]=(bytes<<16)|(burst<<8)|(type<<3)|(iso?0:3u<<1);
    ctx[2]=(UINTN)r->p|1;ctx[3]=0;
    ctx[4]=(periodic?payload<<16:0)|(iso?payload:8u);
}
static void xendpoint(XSlot *s,XRing *r,unsigned ep,unsigned type,unsigned max_packet,unsigned interval){
    unsigned bytes=max_packet&2047,burst=max_packet>>11;
    xendpoint_plan(s,r,ep,type,(UsbEndpointPlan){bytes,burst,0,bytes*(burst+1),interval});
}
static int xcommit_endpoints(XSlot *s){
    return xep_command(s,12,0,(UINTN)s->input);
}
