// USB Bulk-Only Transport, LUN 0. The slot serializes command, data and
// status. Probe replies stay in the DMA page until the next command.
enum {
    BOT_BLOCK=512, BOT_PAGE=4096,
    SCSI_READY=0, SCSI_SENSE=3, SCSI_INQUIRY=0x12, SCSI_MODE=0x1a,
    SCSI_CAPACITY=0x25, SCSI_READ=0x28, SCSI_WRITE=0x2a, SCSI_SYNC=0x35
};
// Only READ/WRITE use a caller buffer. Other commands consume the reply
// in place. 1 = success, 0 = check condition, -1 = transport error.
static int bot_request(XSlot *s,UINT8 op,UINT32 sector,unsigned len,UINT8 *data){
    if(s->retiring||len>BOT_PAGE)return -1;
    UINT8 *a=usb_host_buffer(s),*csw=usb_host_status(s);
    int write=op==SCSI_WRITE,blocks=write||op==SCSI_READ;
    zero(a+13,18);
    if(blocks){
        if(!data||!len||len%BOT_BLOCK)return -1;
        a[14]=10;put32(a+17,sector);put16(a+22,len/BOT_BLOCK);
    }else switch(op){
    case SCSI_READY:case SCSI_SENSE:case SCSI_INQUIRY:case SCSI_MODE:
        a[14]=6;a[19]=len;
        if(op==SCSI_MODE)a[17]=sector;
        break;
    case SCSI_SYNC:case SCSI_CAPACITY:a[14]=10;break;
    default:return -1;
    }
    // All native targets are little endian. The SCSI fields above are big endian.
    UINT32 tag=++s->tag;
    __builtin_memcpy(a,"USBC",4);
    __builtin_memcpy(a+4,&tag,4);
    __builtin_memcpy(a+8,&len,4);
    a[12]=len&&!write?128:0;a[15]=op;
    s->phase=(op<<4)+1;
    if(usb_host_bulk(s,0,a,31)!=31)return -1;
    s->phase++;
    if(write)__builtin_memcpy(a,data,len);
    int got=len?usb_host_bulk(s,!write,a,len):0;
    if(got==-1)return -1;
    s->phase++;
    // A stalled data pipe still needs status. Retry a cleared CSW stall once.
    int n=usb_host_bulk(s,1,csw,13);
    if(n==-2)n=usb_host_bulk(s,1,csw,13);
    if(n!=13||s->retiring||__builtin_memcmp(csw,"USBS",4)||u32le(csw+4)!=tag)return -1;
    unsigned residue=u32le(csw+8);
    if(residue>len||csw[12]>1)return -1;
    if(csw[12])return 0;
    if(got<0)return -1;
    if(blocks||op==SCSI_CAPACITY){
        if((unsigned)got!=len||residue)return -1;
        if(op==SCSI_READ)__builtin_memcpy(data,a,len);
    }else{
        // A variable reply is bounded by both reported lengths.
        unsigned used=len-residue;
        if((unsigned)got<used)used=got;
        if(op==SCSI_MODE&&(used<4||(len>4&&a[0]+1u>used)))return 0;
        if(op==SCSI_SENSE&&(used<4||((a[0]&127)<0x72&&used<14)))return -1;
    }
    s->diag=s->phase=0;
    io_batch(s,tag);
    return s->retiring?-1:1;
}
static int bot_sense(XSlot *s){
    if(bot_request(s,SCSI_SENSE,0,18,NULL)!=1)return 0;
    const UINT8 *a=usb_host_buffer(s);
    switch(a[0]&127){
    case 0x70:case 0x71:
        if(a[7]<6)return 0;
        s->sense=((a[2]&15)<<16)|(a[12]<<8)|a[13];return 1;
    case 0x72:case 0x73:
        s->sense=((a[1]&15)<<16)|(a[2]<<8)|a[3];return 1;
    default:return 0;
    }
}
// Read sense only on check condition, never after a transport error.
static int bot_checked(XSlot *s,UINT8 op,unsigned page,unsigned len){
    int rc=bot_request(s,op,page,len,NULL);
    return rc||bot_sense(s)?rc:-1;
}
