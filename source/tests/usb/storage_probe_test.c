// Script only the wire. Exercise the real BOT, sense, readiness and cache paths.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "core/timers/units.h"
#include "core/dma.h"
#include "filesystem/disk.h"
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef size_t UINTN;
#include "network/wire.h"
typedef struct {
    UINT64 capacity,probe_due;
    unsigned sector_size,probe_tries,retiring,sense,cache,mode,protection,writable;
    unsigned phase,tag,diag;
} XSlot;
static const UINT64 hz=1000000;
static UINT64 now;
static UINT64 ticks(void){return now;}
static void io_batch(XSlot *s,unsigned tag){assert(s->tag==tag);}
static UINT8 dma[4096],csw[13];
static UINT8 *usb_host_buffer(XSlot *s){(void)s;return dma;}
static UINT8 *usb_host_status(XSlot *s){(void)s;return csw;}
static int usb_host_bulk(XSlot *,int,UINT8 *,unsigned);
#include "drivers/usb/classes/storage/usb_bot.h"
#include "drivers/usb/classes/storage/storage_probe.h"

typedef struct {
    unsigned op,arg,len,status,residue,short_by,stall,bad_tag,remove;
    UINT8 data[BOT_BLOCK];
} Command;
static Command queue[6];
static unsigned posted,done;
static Command *expect(unsigned op,unsigned arg,unsigned len){
    assert(posted<sizeof queue/sizeof *queue&&len<=BOT_BLOCK);
    Command *c=queue+posted++;
    *c=(Command){.op=op,.arg=arg,.len=len};
    return c;
}
static void drained(void){
    assert(done==posted);
    done=posted=0;
}
static int usb_host_bulk(XSlot *s,int in,UINT8 *a,unsigned len){
    assert(done<posted&&!s->retiring);
    Command *c=queue+done;
    int write=c->op==SCSI_WRITE;
    assert((s->phase>>4)==c->op);
    switch(s->phase&15){
    case 1:
        assert(!in&&a==dma&&len==31&&!memcmp(a,"USBC",4));
        assert(u32le(a+4)==s->tag&&u32le(a+8)==c->len);
        assert(a[12]==(c->len&&!write?128:0)&&!a[13]&&a[15]==c->op);
        if(write||c->op==SCSI_READ)
            assert(a[14]==10&&get32(a+17)==c->arg&&be16(a+22)==c->len/BOT_BLOCK);
        else if(c->op==SCSI_CAPACITY||c->op==SCSI_SYNC)assert(a[14]==10);
        else assert(a[14]==6&&a[17]==c->arg&&a[19]==c->len);
        return 31;
    case 2:
        assert(a==dma&&in==!write&&len==c->len&&c->short_by<=len);
        if(write)assert(!memcmp(a,c->data,len));
        else memcpy(a,c->data,len-c->short_by);
        return len-c->short_by;
    case 3:
        assert(in&&a==csw&&len==13);
        if(c->stall){c->stall--;return -2;}
        memcpy(a,"USBS",4);memcpy(a+4,&s->tag,4);memcpy(a+8,&c->residue,4);
        a[4]^=c->bad_tag;a[12]=c->status;
        if(c->remove)s->retiring=1;
        done++;return 13;
    default:assert(0);return -1;
    }
}
static void readiness(void){
    for(unsigned mode=0;mode<4;mode++){
        XSlot s={0};
        now=1000;
        unsigned attempts=!mode?4:mode==1?8:1;
        for(unsigned i=0;i<attempts;i++){
            s.probe_due=0;
            if(!i)expect(SCSI_INQUIRY,0,36);
            Command *ready=expect(SCSI_READY,0,0);
            int success=!mode&&i==3;
            if(success){
                UINT8 *a=expect(SCSI_CAPACITY,0,8)->data;
                put32(a,7);put32(a+4,512);
                a=expect(SCSI_MODE,63,4)->data;a[0]=3;a[2]=128;
            }else if(mode==3)ready->remove=1;
            else{
                ready->status=1;
                UINT8 *a=expect(SCSI_SENSE,0,18)->data;
                a[0]=0x70;a[2]=2;a[7]=10;a[12]=mode==2?0x3a:4;a[13]=1;
            }
            assert(xcapacity(&s)==success);drained();
            if(i+1<attempts){
                assert(!s.capacity&&s.probe_due==now+100000);
                now=s.probe_due;
            }
        }
        assert(!s.probe_due&&!s.writable);
        if(!mode)assert(s.capacity==4096&&s.protection==2);
        else assert(!s.capacity);
    }
}
static void protection(void){
    for(unsigned mode=0;mode<5;mode++){
        XSlot s={0};
        expect(SCSI_MODE,63,4)->data[0]=3;
        Command *sync=expect(SCSI_SYNC,0,0);
        if(mode){
            sync->status=1;
            UINT8 *a=expect(SCSI_SENSE,0,18)->data;
            a[0]=0x72;a[1]=5;
            Command *page=expect(SCSI_MODE,8,36);
            a=page->data;a[0]=6;a[4]=8;a[5]=1;
            if(mode==2)a[6]=4; // Write cache enabled.
            if(mode==3)a[5]=2; // Declared page extends beyond the response.
            if(mode==4){page->residue=30;page->short_by=29;expect(SCSI_SENSE,0,18)->data[0]=0x72;}
        }
        assert(xprotection(&s)&&s.protection==1);
        assert(s.writable==(mode<=1)&&s.cache==(mode<=1?mode+1:0));
        drained();
    }
}
static void transport(void){
    XSlot s={.tag=0x12345678};
    UINT8 block[BOT_BLOCK]={0};
    assert(bot_request(&s,SCSI_READ,0,sizeof block,NULL)==-1);
    assert(bot_request(&s,SCSI_WRITE,0,sizeof block,NULL)==-1);
    assert(bot_request(&s,SCSI_READ,0,sizeof block-1,block)==-1);
    for(unsigned i=0;i<3;i++){
        Command *c=expect(SCSI_READ,0x12345678,sizeof block);
        memset(c->data,0xaa,sizeof block);
        if(i==0)c->bad_tag=1;
        if(i==1)c->residue=1;
        if(i==2)c->short_by=1;
        assert(bot_request(&s,SCSI_READ,c->arg,sizeof block,block)==-1);
        for(unsigned j=0;j<sizeof block;j++)assert(!block[j]);
        drained();
    }
    Command *c=expect(SCSI_WRITE,10,sizeof block);
    c->stall=1;memset(c->data,0xab,sizeof block);memset(block,0xab,sizeof block);
    assert(bot_request(&s,SCSI_WRITE,10,sizeof block,block)==1&&!s.phase);
    c=expect(SCSI_SENSE,0,18);c->data[0]=0x70;c->data[7]=10;c->short_by=5;
    assert(!bot_sense(&s));
    drained();
}
int main(void){
    readiness();protection();transport();
    puts("PASS USB retry deadlines, absent medium, unplug, cache policy, BOT tag, residue, short data and stall");
}
