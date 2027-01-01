#include "core/memory/dma_region.h"
// Boot storage. The reference profile pins NVMe LABDATA and the boot ESP.
// Portable installations bind a single GPT/FAT volume on NVMe or SATA.
#ifndef LAB_STORAGE_H
#define LAB_STORAGE_H
#include "core/dma.h"
#include "pair.h"
#include "filesystem/volume.h"
#include "platform/pci_config.h"
#ifdef NATIVE_PORTABLE
#include "platform/portable.h"
#include "drivers/ahci/command.h"
static struct {unsigned selected,index,active;} ahci;
#else
#include "platform/optiplex.h"
#include "filesystem/labdisk.h"
#endif
extern int ws_mount(void);
extern void ws_disable(void);
static unsigned nv_irq_mode,nv_timeouts;
static UINT64 nv_waits;
static uint64_t nv_bsp_reads;
static void nv_prepare_irq(void);
static void nvme_events(void);
static int lab_enabled;
static int esp_enabled;

// Stage 20 means the boot volume passed validation on either controller.
enum { STORAGE_REFERENCE, STORAGE_NVME, STORAGE_AHCI, STORAGE_LIVE };
static inline unsigned storage_profile(void){
#ifdef NATIVE_PORTABLE
    return live_mode?STORAGE_LIVE:ahci.selected?STORAGE_AHCI:STORAGE_NVME;
#else
    return STORAGE_REFERENCE;
#endif
}
static inline int storage_nvme(void){
    return storage_profile()==STORAGE_REFERENCE||storage_profile()==STORAGE_NVME;
}
static inline const char *storage_name(void){
    return storage_nvme()?"NVMe":storage_profile()==STORAGE_AHCI?"SATA (AHCI)":"Live RAM";
}

enum { QDEPTH=NV_PAIR_DEPTH, NV_READ_PAGES=NV_PAIR_READS, NV_READ_SECTORS=8*NV_READ_PAGES,
       NV_GROUP_BYTES=NV_READ_PAGES*4096 };
_Static_assert(2*NV_READ_PAGES<QDEPTH,"Leave a submission queue slot empty");
typedef struct {
    UINT32 sq[QDEPTH][16];
    UINT8 sq_pad[4096-QDEPTH*64];
    volatile UINT32 cq[QDEPTH][4];
    UINT8 cq_pad[4096-QDEPTH*16];
} QueuePages;
typedef struct {
#ifdef NATIVE_PORTABLE
    union {QueuePages q[2];AhciSlot sata;};
#else
    QueuePages q[2];
#endif
    UINT8 data[2*NV_GROUP_BYTES];
} StoragePages;
_Static_assert(sizeof(StoragePages)==(4+2*NV_READ_PAGES)*4096,"NVMe DMA pages");
typedef struct {UINT16 tail, head, phase, cid;} Cursor;
// Two BSP reader groups and one private slot per worker. A writer (or
// ESP client) reserves the entire set. Waiting writers preserve FIFO.
enum { NV_BSP_READERS=3, NV_EXCLUSIVE=(1u<<(2+NV_PAIR_WORKERS))-1 };
typedef struct NvWait {
    struct NvWait *next,*prev;
    unsigned shared,mask,core;
    UINT32 id;
} NvWait;
static struct {
    StoragePages *dma;
    Cursor cursor[2];
    NvWait *first,*last;
    unsigned reserved,late;
    UINT32 pci, id, ns, stride, read_count, stage, err;
    UINT64 mmio, started, counted;
    Volume vol;
} nv;
// Boot CPU only. One outstanding admin command, independent of the I/O queues.
static struct {
    UINT32 requested,granted,result,status,optional;
    QueuePages *extra;
} nv_admin;

static UINT32 reg_get(unsigned offset){
    return *(volatile UINT32 *)(UINTN)(nv.mmio+offset);
}
static void reg_set(unsigned offset,UINT32 value){
    *(volatile UINT32 *)(UINTN)(nv.mmio+offset)=value;
}
static void queue_addr(unsigned at,UINT64 value){
    reg_set(at,(UINT32)value);reg_set(at+4,(UINT32)(value>>32));
}
static int nv_ready(void *ctx){
    UINT32 status=reg_get(0x1c),ready=*(UINT32 *)ctx;
    if(status==~0u||(ready&&(status&2)))return IO_FAILED;
    return (status&1)==ready;
}
static int wait_ready(UINT32 ready){
    return io_probe(nv_ready,&ready,NULL,ticks()+5*hz,ticks_us(100))==IO_DONE;
}
typedef struct {
    volatile UINT32 *entry;
    UINT32 phase;
} NvCompletion;
static int nv_complete(void *ctx){
    NvCompletion *c=ctx;
    if(((c->entry[3]>>16)&1)==c->phase)return IO_DONE;
    return (reg_get(0x1c)&2)?IO_FAILED:IO_PENDING;
}
// No general command interface. All queue parameters and transfer lengths are fixed.
enum Operation {IDENTIFY_CTRL,IDENTIFY_NS,SET_QUEUES,CREATE_CQ,CREATE_SQ,READ_SECTOR,LAB_READ,LAB_WRITE,ESP_READ,ESP_WRITE};
// Independent leases share the controller CQ. Each owns up to four PRP1
// pages and retains them until its own client has consumed the result.
typedef struct {
    EngineChannel lease;
    UINT64 seen;
    UINT16 cid;
    unsigned q,pending;
} NvGroup;
static NvGroup nv_io,nv_peer;
static inline NvGroup *nv_other(NvGroup *g){return g==&nv_io?&nv_peer:&nv_io;}
static inline UINT8 *nv_data(NvGroup *g){
    return nv.dma->data+(g==&nv_io?0:NV_GROUP_BYTES);
}
static int nv_queue_idle(void){
    return !nv.reserved&&!nv.first&&!channel_busy(&nv_io.lease)&&!channel_busy(&nv_peer.lease);
}
static inline unsigned nv_per_page(void){return 4096u>>__builtin_ctz(nv.vol.disk.bytes);}
static UINT32 nv_begin_group(NvGroup *g,enum Operation op,UINT64 lba,unsigned n,const UINT8 *src){
    if(!storage_nvme())return 0; // includes raw NVMe diagnostic callers
    if(channel_busy(&g->lease)||(g==&nv_peer&&op!=LAB_READ))return 0;
    if((op==LAB_WRITE||op==ESP_WRITE)!=!!src)return 0;
    if(nv.err||(nv.stage!=20&&ticks()-nv.started>=8*hz))return 0;
    unsigned q=op>=READ_SECTOR,pending=1;
    Cursor *c=&nv.cursor[q];
    QueuePages *page=&nv.dma->q[q];
    UINT32 *sq=page->sq[c->tail];
    UINTN buf=(UINTN)nv_data(g);
    if(!q){
        zero((UINT8 *)sq,64);
        nv_admin.status=nv_admin.result=0;
        nv_admin.optional=op==SET_QUEUES||((op==CREATE_CQ||op==CREATE_SQ)&&lba);
        if(nv_admin.optional&&reg_get(0x1c)!=1){nv.err=0x10001;return 0;}
    }
    switch(op){
    case IDENTIFY_CTRL: sq[0]=6;sq[10]=1;break;
    case IDENTIFY_NS: sq[0]=6;sq[1]=nv.ns;break;
    case SET_QUEUES:
        // FID 07h counts are zero-based. Queue one always belongs to the BSP.
        if(nv.stage!=12||!nv_admin.requested||nv_admin.requested>NV_PAIR_WORKERS)return 0;
        sq[0]=9;sq[10]=7;sq[11]=nv_admin.requested*0x10001u;buf=0;break;
    case CREATE_CQ: case CREATE_SQ:{
        if(lba>nv_admin.granted||lba>NV_PAIR_WORKERS)return 0;
        QueuePages *rings=lba?nv_admin.extra:&nv.dma->q[1];
        if(!rings)return 0;
        unsigned slot=(unsigned)lba,qid=slot+1;
        sq[10]=((QDEPTH-1)<<16)|qid;
        if(op==CREATE_CQ){
            sq[0]=5;buf=(UINTN)rings->cq;
            sq[11]=(slot<<16)|3; // MSI-X index, interrupt enable, contiguous
        }else{
            sq[0]=1;buf=(UINTN)rings->sq;
            sq[11]=(qid<<16)|1; // private CQ, contiguous
        }
        break;
    }
    case LAB_READ: case LAB_WRITE:
        if(!lab_enabled||nv.stage!=20||n>(op==LAB_READ?NV_READ_PAGES:1)*nv_per_page()||!lab_range(lba,n))return 0;
#ifdef NATIVE_PORTABLE
        lba+=binding.first;
#else
        lba+=LAB_FIRST;
#endif
        // A fast client can wrap through 65,536 commands while the other
        // group waits. Skip its live CID interval, even across zero.
        NvGroup *other=nv_other(g);
        if(other->pending&&(UINT16)(other->cid-c->cid-1)<2*NV_READ_PAGES-1)c->cid=other->cid;
        break;
    case ESP_READ: case ESP_WRITE:
        if(!esp_enabled||nv.stage!=20||!n||n>nv_per_page()||
           lba>=nv.vol.disk.count||n>nv.vol.disk.count-lba)return 0;
        lba+=nv.vol.disk.first;
        break;
    case READ_SECTOR:
        if(lba>=nv.vol.disk.blocks)return 0;
        n=1;break;
    default:return 0;
    }
    if(q){
        pending=nv_payload(page->sq,&c->tail,&c->cid,nv.ns,buf,lba,n,src!=NULL,nv_per_page());
        if(src)cp((UINT8 *)buf,src,n*nv.vol.disk.bytes);
    }else{
        sq[0]|=(UINT32)(++c->cid)<<16;
        sq[6]=(UINT32)buf;sq[7]=(UINT64)buf>>32;
        c->tail=(c->tail+1)%QDEPTH;
    }
    UINT64 now=ticks();
    UINT32 id=channel_begin(&g->lease,channel_deadline(now,2*hz));
    g->q=q;g->pending=pending;
    // Inspect once on submission, then only after an IRQ or at timeout.
    g->seen=nv_irqs-1;
    g->cid=c->cid;
    unsigned db=0x1000+2*q*nv.stride;
    dma_publish32((volatile UINT32 *)(UINTN)(nv.mmio+db),c->tail);
    return id;
}
// Boot, raw sector and paired diagnostic reads must own the whole queue.
static UINT32 nv_begin(enum Operation op,UINT64 lba,unsigned n,const UINT8 *src){
    if(!nv_queue_idle()||io_busy(&nv))return 0;
    return nv_begin_group(&nv_io,op,lba,n,src);
}
// Both clients can collect CQEs. Settle the peer's bits, but only its
// original caller may release the lease or use the associated data.
static int nv_collect(NvGroup *g,Engine *e){
    unsigned q=g->q;
    Cursor *c=&nv.cursor[q];
    NvGroup *peer=nv_other(g);
    unsigned first=c->head;
    int rc=IO_DONE;
    while(g->pending||peer->pending){
        volatile UINT32 *cq=nv.dma->q[q].cq[c->head];
        NvCompletion pending={cq,c->phase};
        // Finish this caller without a status MMIO read on the peer's behalf.
        if(!g->pending&&((cq[3]>>16)&1)!=c->phase)break;
        UINT64 end=g->lease.end;
        if(peer->pending&&tick_before(peer->lease.end,end))end=peer->lease.end;
        rc=engine_poll(e,nv_complete,&pending,end);
        if(rc!=IO_DONE)break;
        dma_acquire();
        UINT32 info=cq[3];
        NvGroup *to=g;
        unsigned bit=nv_match(g->pending,g->cid,(UINT16)info);
        if(!bit){to=peer;bit=nv_match(peer->pending,peer->cid,(UINT16)info);}
        UINT32 queue=cq[2];
        if((queue>>16)!=q||(UINT16)queue>=QDEPTH||to->q!=q||!bit){
            nv.err=0x10001;rc=IO_FAILED;break;
        }
        to->pending&=~bit;
        if(to==peer&&!peer->pending){e->delay=0;io_again=1;}
        // Keep the first command error and drain its siblings before
        // releasing any page. An untrusted or missing CQE quarantines all.
        if(!q){
            // A correctly tagged rejection of an optional admin feature is
            // recoverable. Invalid tags, a timeout or CFS still quarantine.
            nv_admin.result=cq[0];
            nv_admin.status=info>>17;
            if(!nv_admin.optional)nv.err=nv_admin.status;
        }else if(!nv.err){
            nv.err=info>>17;
            if(nv.err&&nv.first)io_again=1;
        }
        if(++c->head==QDEPTH){c->head=0;c->phase^=1;}
    }
    if(first!=c->head)reg_set(0x1000+(2*q+1)*nv.stride,c->head);
    if(!g->pending&&!peer->pending&&((nv.dma->q[q].cq[c->head][3]>>16)&1)==c->phase){
        nv.err=0x10001;
        return IO_FAILED;
    }
    return rc;
}
// A failed suspension is just as final for the caller as a lost completion.
// Both groups share the CQ. Revoke both callers before either can return
// data or publish another command. A stale ticket cannot revoke a new one.
static void nv_quarantine(NvGroup *g,UINT32 id,int late){
    if(!channel_cancel(&g->lease,id))return;
    EngineChannel *other=&nv_other(g)->lease;
    if(channel_cancel(other,channel_ticket(other))||nv.first)io_again=1;
    if(!nv.err)nv.err=0x10000;
    nv.late=late&&g->q&&nv.stage==20;
}
// Shutdown only. A timeout or rejected park can leave valid completions
// behind. Consume only the CQEs already present (at most two groups).
// No retry, new command, reset, or return of data to a detached caller.
static int nv_power_idle(void){
#ifdef NV_WORKER_IDLE
    if(!NV_WORKER_IDLE())return 0;
#endif
    if(nv_queue_idle())return 1;
    if(!nv.late||nv.first||nv.reserved||channel_live(&nv_io.lease)||
       channel_live(&nv_peer.lease))return 0;
    nv.late=0;
    // Trust RDY alone. A reset, shutdown, pause or fatal status cannot
    // establish that these entries still belong to the same live queue.
    if(nv.stage!=20||reg_get(0x1c)!=1)return 0;
    Engine e={ticks(),0};
    if(nv_collect(nv_io.pending?&nv_io:&nv_peer,&e)==IO_FAILED)return 0;
    if(nv_io.pending||nv_peer.pending){
        nv.late=1;
        return 0;
    }
    // Never release the pages if the controller disappeared during collection.
    if(reg_get(0x1c)!=1)return 0;
    channel_quiesce(&nv_io.lease);
    channel_quiesce(&nv_peer.lease);
    // Keep nv.err latched. Retirement permits power control, never new I/O.
    return 1;
}
static int nv_poll(NvGroup *g,UINT32 id,Engine *e){
    EngineChannel *lease=&g->lease;
    if(!channel_active(lease,id))return IO_FAILED;
    UINT64 irq=nv_irqs;
    if(g->pending&&nv_irq_mode&&g->seen==irq&&tick_before(e->now,lease->end)){
        engine_due(e,lease->end);
        return IO_PENDING;
    }
    g->seen=irq;
    int rc=g->pending?nv_collect(g,e):IO_DONE;
    if(rc==IO_PENDING)return rc;
    if(rc!=IO_DONE){
        if(rc==IO_TIMEOUT)nv_timeouts++;
        nv_quarantine(g,id,rc==IO_TIMEOUT);
        return rc;
    }
    channel_retire(lease,id);
    return nv.err?IO_FAILED:IO_DONE;
}
static int nv_step(void *ctx,Engine *e){
    int rc=nv_poll(&nv_io,*(const UINT32 *)ctx,e);
    if(rc&&nv.first)io_again=1;
    return rc;
}
static int execute_nv(enum Operation op,UINT64 lba){
    UINT32 id=nv_begin(op,lba,1,NULL);
    if(!id)return 0;
    UINT64 before=idle_waits;
    int rc=io_await(nv_step,&id,&nv,hz);
    if(rc!=IO_DONE)nv_quarantine(&nv_io,id,1);
    if(nv_io.q&&nv_irq_mode)nv_waits+=idle_waits-before;
    io_batch(&nv,id);
    return rc==IO_DONE&&(op>=READ_SECTOR||!nv_admin.status);
}
static int nv_negotiate(void){
    nv_admin.granted=0;
    if(!nv_admin.requested)return 1;
    if(execute_nv(SET_QUEUES,0)){
        UINT32 sq=nv_admin.result&65535,cq=nv_admin.result>>16;
        nv_admin.granted=sq<cq?sq:cq;
        if(nv_admin.granted>nv_admin.requested)nv_admin.granted=nv_admin.requested;
    }
    return !nv.err&&reg_get(0x1c)==1;
}
// Preserve the complete caller's order across all chunks. A writer waiting
// at the head fences later reads. Only readers of LABDATA can overlap.
static int nv_admit(void *ctx){
    NvWait *w=ctx;
    if(nv.err||nv.stage!=20)return IO_FAILED;
    if(w->core>NV_PAIR_WORKERS)return IO_FAILED;
    // Keep the normal uncontended path constant-time. Earlier reads block
    // only their own queue. A waiting writer fences all subsequent clients.
    for(NvWait *prior=nv.first;prior&&prior!=w;prior=prior->next)
        if(!w->shared||!prior->shared||prior->core==w->core)return IO_PENDING;
    unsigned mask=!w->shared?NV_EXCLUSIVE:
                  w->core?2u<<w->core:(nv.reserved&1?2:1);
    if(nv.reserved&mask)return IO_PENDING;
    if(!nv.reserved&&channel_busy(&nv_io.lease))return IO_PENDING;
    w->mask=mask;
    nv.reserved|=w->mask;
    return IO_DONE;
}
static int nv_reserve(NvWait *w){
    int rc=nv_admit(w);
    if(rc)return rc==IO_DONE;
    // Queue only the caller's own live record. A rejected or expired
    // reservation never posts a descriptor, copies data or retries a write.
    w->prev=nv.last;
    if(nv.last)nv.last->next=w;
    else nv.first=w;
    nv.last=w;
    rc=io_probe(nv_admit,w,w,ticks()+8*hz,INT64_MAX);
    // Independent readers can leave out of order. Unlink in constant time.
    if(nv.first==w)nv.first=w->next;
    else w->prev->next=w->next;
    if(nv.last==w)nv.last=w->prev;
    else{w->next->prev=w->prev;io_again=1;}
    return rc==IO_DONE;
}
static int nv_release(NvWait *w,int ok){
    nv.reserved&=~w->mask;
    if(nv.first)io_again=1;
    return ok;
}
static int nv_client_step(void *ctx,Engine *e){
    NvWait *w=ctx;
    return nv_poll(w->mask==2?&nv_peer:&nv_io,w->id,e);
}
static int nv_blocks(enum Operation op,uint32_t rel,unsigned count,uint8_t *buf){
    NvWait w={.shared=op==LAB_READ};
#ifdef NV_WORKER_SELECTED
    if(w.shared)w.core=NV_WORKER_SELECTED();
#endif
    if(!buf||io_busy(&w)||!nv_reserve(&w))return 0;
#ifdef NV_WORKER_SELECTED
    if(w.core)return nv_release(&w,NV_WORKER_READ(w.core,rel,count,buf));
#endif
    int wr=op==LAB_WRITE||op==ESP_WRITE;
    unsigned limit=(w.shared?NV_READ_PAGES:1)*nv_per_page();
    NvGroup *g=w.mask==2?&nv_peer:&nv_io;
    while(count){
        unsigned n=count>limit?limit:count;
        w.id=nv_begin_group(g,op,rel,n,wr?buf:NULL);
        if(!w.id)break;
        UINT64 before=idle_waits;
        int rc=io_await(nv_client_step,&w,&w,hz);
        if(nv_irq_mode){
            if(nv.counted>before)before=nv.counted;
            nv_waits+=idle_waits-before;nv.counted=idle_waits;
        }
        if(rc!=IO_DONE){
            nv_quarantine(g,w.id,1);
            break;
        }
        if(!wr){
            cp(buf,nv_data(g),n*nv.vol.disk.bytes);
            if(op==LAB_READ)nv_bsp_reads++;
        }
        buf+=n*nv.vol.disk.bytes;rel+=n;count-=n;
        if(n>nv_per_page()){if(io_checkpoint)io_checkpoint(&nv);}
        else io_batch(&nv,w.id);
    }
    return nv_release(&w,!count);
}
#ifdef NATIVE_PORTABLE
#include "drivers/ahci/storage.h"
#endif
int lab_blocks(int wr,uint32_t rel,unsigned count,uint8_t *buf){
    if(!lab_enabled||!buf||!lab_range(rel,count))return 0;
#ifdef NATIVE_PORTABLE
    if(live_mode)return live_blocks(wr,rel,count,buf);
    if(ahci.selected)return ahci_blocks(wr,rel,count,buf);
#endif
    return nv_blocks(wr?LAB_WRITE:LAB_READ,rel,count,buf);
}
int esp_blocks(int wr,uint32_t rel,unsigned count,uint8_t *buf){
    if(!esp_enabled||!count||rel>=nv.vol.disk.count||count>nv.vol.disk.count-rel)return 0;
    return nv_blocks(wr?ESP_WRITE:ESP_READ,rel,count,buf);
}
static const uint8_t *storage_sector(uint64_t lba){
    if(!execute_nv(READ_SECTOR,lba))return NULL;
    nv.read_count++;
    return nv.dma->data;
}
#ifdef NATIVE_PORTABLE
unsigned workspace_sector_size(void){return live_mode?512:nv.vol.disk.bytes;}
static void portable_mount(BootDisk *d){
    uint32_t serial;
    if(!portable_layout(d,&serial)||serial!=binding.serial){nv.stage=14;return;}
    nv.stage=20;
    lab_enabled=1;
    if(!ws_mount())lab_enabled=0;
}
#endif
static __attribute__((cold)) void storage_start(void){
#ifdef NATIVE_PORTABLE
    if(live_mode){
        UINT8 *ram=(void *)(UINTN)pages_get(LIVE_SECTORS/8,0);
        if(!ram)stop("Live workspace needs 32 MiB of contiguous RAM.");
        zero(ram,LIVE_SECTORS*512);
        lab_enabled=1;
        if(!live_mount(ram))stop("Live RAM volume failed to mount.");
        return;
    }
    if(nv.ns!=binding.ns)return;
#endif
    if(nv.stage!=5)return;
    // Keep write authorization tied to the boot partition, never its bus or controller.
    BootDisk *d=&nv.vol.disk;
    if(!platform_boot_disk(d))return;
    nv.stage=6;
#ifdef NATIVE_PORTABLE
    if(ahci.selected){
        if(ahci_start(d))portable_mount(d);
        return;
    }
#endif
    if(pci_read(nv.pci,0)!=nv.id||pci_read(nv.pci,8)>>8!=0x010802)return;
    UINT32 bar0=pci_read(nv.pci,16);
    UINT64 base=bar0&~15u;
    if(bar0&4)base|=(UINT64)pci_read(nv.pci,20)<<32;
    if(base!=nv.mmio||!cache_mmio(base,8192)||!dma_admit32(nv.pci,nv.dma,sizeof(*nv.dma),0))return;
    UINT16 cmd=pci_read(nv.pci,4);
    if((cmd&6)!=6){
        pci_write16(nv.pci,4,cmd|6);
        if((pci_read(nv.pci,4)&6)!=6)return;
    }
    nv.stage=7;
    UINT32 low=reg_get(0),high=reg_get(4);
    if((low&65535)<QDEPTH-1||!(high&32)||(high&0xf0000)||(high&15)>8)return;
    nv.stride=4u<<(high&15);
    nv.started=ticks();
    nv.stage=8;
    reg_set(0x14,0);
    if(!wait_ready(0))return;
    nv_prepare_irq(); // Keep vector zero masked until the admin queue is live.
    nv.cursor[0].phase=nv.cursor[1].phase=1;
    reg_set(0x24,((QDEPTH-1)<<16)|(QDEPTH-1));
    queue_addr(0x28,(UINTN)nv.dma->q[0].sq);
    queue_addr(0x30,(UINTN)nv.dma->q[0].cq);
    fence();
    nv.stage=9;
    reg_set(0x14,(4<<20)|(6<<16)|1);
    if(!wait_ready(1))return;
    nvme_events();
    if(!nv_irq_mode)return;
    nv.stage=10;
    if(!execute_nv(IDENTIFY_CTRL,0))return;
    UINT8 *desc=nv.dma->data;
    if(u16le(desc)!=(nv.id&65535)||!u32le(desc+516))return;
    nv.stage=11;
    if(!execute_nv(IDENTIFY_NS,0))return;
    unsigned format=desc[26]&15;
    if(format>desc[25]||(desc[26]&0x70)||u16le(desc+128+4*format)||
       (desc[29]&7)||desc[130+4*format]!=__builtin_ctz(d->bytes))return;
    d->blocks=u64le(desc);
    if(!d->blocks||d->blocks>0xffffffffffffffffULL/d->bytes)return;
    nv.stage=12;
    if(!nv_negotiate()||!execute_nv(CREATE_CQ,0))return;
    nv.stage=13;
    if(!execute_nv(CREATE_SQ,0))return;
    d->read_one=storage_sector;
#ifdef NATIVE_PORTABLE
    portable_mount(d);
#else
    unsigned check=check_volume(&nv.vol);
    nv.stage=check?13+check:20;
    esp_enabled=!check;
    if(!check && lab_layout(d)){
        lab_enabled=1;
    }
    if(!check && !ws_mount())lab_enabled=0;
#endif
}
#endif
