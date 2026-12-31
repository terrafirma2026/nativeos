// USB Bulk-Only Transport, LUN 0. Writes require a checked MODE SENSE header and a working flush.
// Each command has its own tag. Keep payload and status buffers separate.
static int bulk_resume(XSlot *s,int in){
    unsigned ep=in?s->in:s->out;
    XRing *q=in?&s->rx:&s->tx;
    if(s->retiring||!xctrl(s,0x102,0,usb_address_from_dci(ep),0))return 0;
    // The stalled TD has been consumed. Reset the xHC endpoint and skip
    // the failed TD, retaining the producer cycle across a link TRB.
    if(!xep_command(s,X_RESET_EP,ep,0))return 0;
    if(!xep_command(s,X_SET_DEQUEUE,ep,(UINTN)&q->p[q->tail]|q->cycle))return 0;
    s->stalls++;
    return 1;
}
static int xbulk(XSlot *s,int in,UINT8 *a,unsigned len){
    XRing *q=in?&s->rx:&s->tx;
    // Flash erase and cache flush can take seconds.
    if(s->retiring)return -1;
    unsigned ep=in?s->in:s->out;
    UINT64 p=usb_host_post(q,USB_PIPE_BULK,in,a,len,channel_deadline(ticks(),10*hz));
    if(!p)return -1;
    xkick(s,ep);
    unsigned left=0,code=xtransfer(s,q,ep,p,&left);
    int actual=usb_host_actual(code,left,len,in);
    if(actual>=0)return actual;
    s->diag=code;
    if(code==6&&bulk_resume(s,in))return -2;
    return -1;
}
// 1 = successful transfer, 0 = check condition, -1 = transport error.
static int bot_request(XSlot *s,UINT8 op,UINT32 sector,unsigned len,UINT8 *out){
    if(s->retiring||len>4096||(!out&&len))return -1;
    UINT8 *a=s->data,*csw=s->input+3840;
    UINT32 tag=++s->tag;
    zero(a,31);cp(a,(const UINT8*)"USBC",4);
    for(unsigned i=0;i<4;i++){a[4+i]=tag>>(8*i);a[8+i]=len>>(8*i);}
    int write=op==0x2a;
    a[12]=len&&!write?128:0;a[15]=op;
    switch(op){
    case 0x00:case 0x03:case 0x12:a[14]=6;a[19]=len;break;
    case 0x1a:a[14]=6;a[17]=sector;a[19]=len;break;
    case 0x35:case 0x25:a[14]=10;break;
    case 0x2a:case 0x28:a[14]=10;put32(a+17,sector);put16(a+22,len/512);break;
    default:return -1;
    }
    s->phase=(op<<4)+1;
    if(xbulk(s,0,a,31)!=31)return -1;
    s->phase++;
    if(write)cp(a,out,len);
    int got=len?xbulk(s,!write,a,len):0;
    if(got==-1)return -1;
    s->phase++;
    // A stalled data pipe must still be followed by the command status.
    int n=xbulk(s,1,csw,13);
    if(n==-2)n=xbulk(s,1,csw,13);
    if(n!=13||!eq(csw,(const UINT8*)"USBS",4)||u32le(csw+4)!=tag||
       u32le(csw+8)>len||csw[12]>1||s->retiring)return -1;
    if(csw[12]==1)return 0;
    if(op==0x1a){
        if(got<4||len-u32le(csw+8)<4)return 0;
        if((unsigned)got>len-u32le(csw+8))got=len-u32le(csw+8);
        if(len>4&&a[0]+1>got)return 0;
        zero(out,len);
    }
    if(got<0||((write||op==0x28||op==0x25)&&((unsigned)got!=len||u32le(csw+8))))return -1;
    if(got&&!write)cp(out,a,got);
    s->diag=s->phase=0;
    // The CSW is consumed. Input and audio on this host can run too.
    io_batch(s,tag);
    return 1;
}
static int bot_sense(XSlot *s){
    UINT8 sense[18]={0};
    if(bot_request(s,3,0,18,sense)!=1)return 0;
    if((sense[0]&127)>=0x72)s->sense=((sense[1]&15)<<16)|(sense[2]<<8)|sense[3];
    else s->sense=((sense[2]&15)<<16)|(sense[12]<<8)|sense[13];
    return 1;
}
