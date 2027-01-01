// Storage ownership stays explicit. Core 0 orders filesystem requests and
// writes. A selected reader owns its complete hardware path until retirement.
#ifndef NATIVE_NV_OWNERS_H
#define NATIVE_NV_OWNERS_H
#include "reader.h"
static NvReader nv_readers[NV_PAIR_WORKERS];
// Index 0 covers all other foreground work. Neither task can silently
// migrate to a different queue if its assigned owner is busy or down.
static unsigned nv_read_core[3];
static unsigned nv_selected_reader(void){
    return nv_read_core[executing==&desktop_job?1:executing==&remote_job?2:0];
}
_Static_assert(NV_PAIR_DEPTH==16&&NV_PAIR_READS*8==NV_READ_SECTORS,"NVMe group size");
static void nv_bind_workers(void){
    if(!nv_setup_workers())return;
    for(unsigned i=0;i<NV_PAIR_WORKERS;i++){
        if(!nv_worker_setup[i].qid)continue;
        NvReader *r=nv_readers+i;
#ifdef NATIVE_PORTABLE
        reader_bind(r,nv_worker_setup+i,binding.first,binding.count,hz);
#else
        reader_bind(r,nv_worker_setup+i,LAB_FIRST,LAB_COUNT,hz);
#endif
        if(!owner_bind(&r->owner,speed_pages[i]))r->hw.qid=0;
    }
}
static int nv_workers_idle(void){
    for(unsigned i=0;i<NV_PAIR_WORKERS;i++){
        NvReader *r=nv_readers+i;
        if(r->hw.qid&&(owner_busy(&r->owner)||owner_word(&r->fault)>1))return 0;
    }
    return 1;
}
// At most one explicit recheck per timed-out worker per shutdown attempt.
// A fatal controller or an unconfirmed drain still blocks shutdown.
static int nv_review_workers(UINT64 attempt){
    static UINT64 requested[NV_PAIR_WORKERS];
    for(unsigned i=0;i<NV_PAIR_WORKERS;i++){
        NvReader *r=nv_readers+i;
        if(!r->hw.qid)continue;
        if(owner_busy(&r->owner))return 1;
        if(owner_word(&r->fault)!=2)continue;
        if(requested[i]==attempt||!owner_recheck(&r->owner))return 0;
        requested[i]=attempt;
        return 1;
    }
    return 0;
}
// op=0 reports status. Groups of four select all, desktop or remote.
// Never switch queues under a client. The selected core is session-local.
static int lab_dma(unsigned op,uint64_t *v){
    for(unsigned j=0;j<16;j++)v[j]=0;
    v[0]=nv_read_core[0];v[16]=nv_read_core[1];v[17]=nv_read_core[2];
    if(!storage_nvme())return !op;
    if(nv.stage==20&&lab_enabled){
        v[1]=1;v[4]=1;v[8]=nv_irqs;v[12]=nv_bsp_reads;
        if(nv.err)v[2]=1;
        if((nv.reserved&NV_BSP_READERS)||channel_busy(&nv_io.lease)||channel_busy(&nv_peer.lease))v[3]=1;
    }
    for(unsigned i=0;i<NV_PAIR_WORKERS;i++){
        NvReader *r=nv_readers+i;
        if(!r->hw.qid)continue;
        unsigned k=i+1,bit=1u<<k;
        v[1]|=bit;
        if(owner_busy(&r->owner)||(nv.reserved!=NV_EXCLUSIVE&&(nv.reserved&(bit<<1))))v[3]|=bit;
        if(nv.err||owner_word(&r->fault))v[2]|=bit;
        v[4+k]=r->hw.qid;
        v[8+k]=owner_irqs(&r->owner);
        v[12+k]=__atomic_load_n(&r->reads,__ATOMIC_RELAXED);
    }
    if(!op)return 1;
    unsigned k=(op-1)%4,client=(op-1)/4;
    if(client>2||!(v[1]&(1u<<k)))return 0;
    if(v[2]&(1u<<k))return -2;
    if(power_pending||!nv_queue_idle()||!nv_workers_idle())return -1;
    if(client)nv_read_core[client]=k;
    else nv_read_core[0]=nv_read_core[1]=nv_read_core[2]=k;
    v[0]=nv_read_core[0];v[16]=nv_read_core[1];v[17]=nv_read_core[2];
    return 1;
}
static int reader_post(unsigned i,uint32_t rel,unsigned n,OwnerReply *reply){
    if(i>=NV_PAIR_WORKERS||!lab_enabled||nv.err||nv.stage!=20||
       !n||n>NV_READ_PAGES*nv_per_page()||!lab_range(rel,n))return 0;
    NvReader *r=nv_readers+i;
    if(!r->hw.qid||owner_busy(&r->owner)||owner_word(&r->fault))return 0;
    r->relative=rel;r->count=n;
    return owner_post(&r->owner,reply,ticks()+3*hz);
}
// Replies share the worker IPI. A missed notification still leaves
// the ticket check at the original timeout.
_Static_assert(NV_PAIR_WORKERS<=WAKE_READERS,"worker wake lanes");
static int nv_worker_join(void *ctx,Engine *turn){
    int rc=owner_join(ctx,turn);
    if(!rc){
        NvReader *r=((OwnerReply *)ctx)->owner->context;
        io_listen(&io_slots[WAKE_READER+(r-nv_readers)]);
    }
    return rc;
}
static int nv_worker_read(unsigned core,uint32_t rel,unsigned count,uint8_t *dst){
    if(!core||core>NV_PAIR_WORKERS||!lab_range(rel,count))return 0;
    NvReader *r=nv_readers+core-1;
    unsigned limit=NV_READ_PAGES*nv_per_page();
    while(count){
        unsigned n=count>limit?limit:count;
        OwnerReply reply;
        if(!reader_post(core-1,rel,n,&reply))return 0;
        int rc=io_await(nv_worker_join,&reply,&reply);
        if(rc!=IO_DONE){
            // No client pointer was ever exported. A late DMA cannot touch
            // the retired caller. Fence writes if retirement is uncertain.
            if(!owner_replied(&reply)||owner_word(&r->fault)>1)
                nv.err=0x10002;
            return 0;
        }
        cp(dst,reader_data(r),n*nv.vol.disk.bytes);
        count-=n;rel+=n;dst+=n*nv.vol.disk.bytes;
        if(count&&io_checkpoint)io_checkpoint(&nv);
    }
    return 1;
}
#endif
