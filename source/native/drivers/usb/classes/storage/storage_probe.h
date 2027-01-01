// SYNCHRONIZE CACHE must work unless a complete caching page explicitly
// reports write-through. A missing or malformed page leaves the disk read-only.
static int xcache(XSlot *s){
    int rc=bot_checked(s,SCSI_SYNC,0,0);
    if(rc<0)return 0;
    if(rc){s->writable=s->cache=1;return 1;}
    if((s->sense>>16)!=5)return 1;
    rc=bot_checked(s,SCSI_MODE,8,36);
    if(rc<=0)return !rc;
    const UINT8 *a=usb_host_buffer(s);
    unsigned j=4+a[3],end=1+a[0]; // BOT checked the returned page length.
    if(!(a[2]&128)&&j+3<=end&&(a[j]&127)==8&&a[j+1]&&
       j+2+a[j+1]<=end&&!(a[j+2]&4)){
        s->cache=2;s->writable=1;
    }
    return 1;
}
// Some targets only implement current page 0.
static int xprotection(XSlot *s){
    for(unsigned k=0;k<2;k++){
        int rc=bot_checked(s,SCSI_MODE,k?0:0x3f,4);
        if(rc<0)return 0;
        if(!rc)continue;
        const UINT8 *a=usb_host_buffer(s);
        s->mode=get32(a);
        if(a[2]&128){s->protection=2;return 1;}
        if(a[0]<3)continue;
        s->protection=1;
        return xcache(s);
    }
    return 1;
}
// One readiness attempt per deadline. Keep the host available to other slots.
static int xcapacity(XSlot *s){
    if(!s->probe_tries&&bot_checked(s,SCSI_INQUIRY,0,36)<0)return 0;
    int rc=bot_checked(s,SCSI_READY,0,0);
    if(rc>0)rc=bot_checked(s,SCSI_CAPACITY,0,8);
    if(rc<0)return 0;
    if(!rc){
        if((s->sense>>8)!=0x023a&&++s->probe_tries<8)
            s->probe_due=channel_deadline(ticks(),ticks_for(hz,100,1000));
        return 0;
    }
    const UINT8 *a=usb_host_buffer(s);
    UINT32 last=get32(a),size=get32(a+4);
    if(last==0xffffffff||!size)return 0;
    s->capacity=((UINT64)last+1)*size;s->sector_size=size;
    return size!=BOT_BLOCK||xprotection(s);
}
