#include "usb_bot.h"
#include "storage_probe.h"
extern void ws_usb_remove(unsigned);
extern int ws_usb_mount(unsigned);
static XSlot *usb_disk[X_MOUNTS],*usb_mounting[X_MOUNTS];
// Reserve a name before the mount can park. Only the probing task may
// resolve that name for its filesystem reads until mount succeeds.
static XSlot *xmedia(unsigned i){
    if(i>=X_MOUNTS)return NULL;
    if(usb_disk[i])return usb_disk[i];
    XSlot *s=usb_mounting[i];
    return s&&(!io_park||executing==&s->host->task)?s:NULL;
}
extern unsigned usb_writable(unsigned);
extern const char *usb_readonly_reason(unsigned);
extern int ws_usb_eject(unsigned);
uint32_t usb_capacity(unsigned i){
    XSlot *s=xmedia(i);
    return s&&!s->retiring?s->capacity/512:0;
}
int usb_can_write(unsigned i){
    XSlot *s=xmedia(i);
    return s&&s->writable&&!s->retiring;
}
int usb_flush(unsigned i){
    XSlot *s=xmedia(i);
    if(!s||!s->writable||!xlock(s))return 0;
    int ok=xmedia(i)==s;
    if(ok&&s->cache!=2){ // Only WCE=0 explicitly permits skipping the flush.
        int rc=bot_request(s,0x35,0,0,NULL);
        if(!rc)bot_sense(s);
        ok=rc==1&&!s->retiring;
    }
    xunlock(s);
    return ok;
}
// Fixed LUN and bounded READ/WRITE(10) transfers.
// DMA stays in the device's own page until the tag and residue are checked.
static int usb_transfer_locked(XSlot *s,UINT32 sector,unsigned count,UINT8 *dst,int wr){
    while(count){
        unsigned n=count>8?8:count;
        UINT64 start=wr?ticks():0;
        int rc=bot_request(s,wr?0x2a:0x28,sector,n*512,dst);
        if(rc!=1){
            s->failed_phase=s->phase;
            s->failed_io=wr?2:1;s->failed_lba=sector;s->failed_result=rc?2:1;
            if(!rc)bot_sense(s);
            return 0;
        }
        if(wr){
            s->writes++;
            unsigned elapsed=(ticks()-start)/(hz/1000);
            if(elapsed>s->slowest)s->slowest=elapsed;
        }
        sector+=n;count-=n;dst+=n*512;
    }
    return !s->retiring;
}
static int usb_transfer(unsigned drive,UINT32 sector,unsigned count,UINT8 *dst,int wr){
    XSlot *s=xmedia(drive);
    if(!s||!s->ready||s->sector_size!=512||!count||(wr&&!s->writable)||
       (UINT64)sector+count>s->capacity/512||!xlock(s))return 0;
    int ok=xmedia(drive)==s&&usb_transfer_locked(s,sector,count,dst,wr);
    xunlock(s);
    return ok;
}
int usb_blocks(unsigned i,uint32_t s,unsigned n,uint8_t *b){return usb_transfer(i,s,n,b,0);}
int usb_store(unsigned i,uint32_t s,unsigned n,const uint8_t *b){
    return usb_transfer(i,s,n,(uint8_t*)b,1);
}
static int usb_eject(unsigned i){
    XSlot *s=i<X_MOUNTS?usb_disk[i]:NULL;
    if(!s||s->ejecting||!xpin(s))return 0;
    // Keep filesystem -> slot lock order. Eject flushes through usb_flush.
    s->ejecting=1;
    int ok=ws_usb_eject(i)&&usb_disk[i]==s&&!s->retiring;
    if(ok){
        s->ejected=1;usb_disk[i]=NULL;usb_changed();
        // A raw diagnostic read may have bypassed the filesystem gate.
        // Stop admitting new readers before waiting for its final CSW.
        if(io_locked(&s->serial)){io_lock(&s->serial);io_unlock(&s->serial);}
    }
    s->ejecting=0;
    xunpin(s);
    return ok;
}
// Leave earlier controllers their drive names when several capacity
// probes overlap. A slower disk never has to finish before a peer mounts.
static unsigned xmount_index(XSlot *s){
    unsigned earlier=0,index=X_MOUNTS;
    for(unsigned h=0;h<xhost_count&&xhosts+h!=s->host;h++){
        XHost *hc=xhosts+h;
        for(unsigned j=0;j<hc->used;j++){
            XSlot *peer=hc->slots_used[j];
            if(peer&&!peer->retiring&&peer->storage_probe)earlier++;
        }
    }
    for(unsigned i=0;i<X_MOUNTS;i++)if(!usb_disk[i]&&!usb_mounting[i]){
        index=i;
        if(!earlier)break;
        earlier--;
    }
    return index;
}
static void xmount(XSlot *s){
    if(s->retiring||s->cls!=USB_STORAGE||s->sector_size!=512||!s->ready)return;
    unsigned i=xmount_index(s);
    if(i==X_MOUNTS)return;
    usb_mounting[i]=s;
#ifdef USB_WORKSPACE
    if(claim_workspace(i)){
        if(s->retiring)lost_workspace(i);
        else usb_disk[i]=s;
    }else
#endif
    if(ws_usb_mount(i)){
        if(s->retiring)ws_usb_remove(i);
        else{
            usb_disk[i]=s;usb_changed();
#ifdef usb_log
            usb_log("USB storage mounted\n");
#endif
        }
    }
    usb_mounting[i]=NULL;
}
static int xstorage_pipes(XSlot *s,UsbInterface f){
    if(!xring(s->host,&s->rx)||!xring(s->host,&s->tx))return 0;
    xcontext(s,0,0);
    xendpoint(s,&s->rx,f.in,X_BULK_IN,f.bytes,0);
    xendpoint(s,&s->tx,f.out,X_BULK_OUT,f.out_bytes,0);
    return xcommit_endpoints(s);
}
