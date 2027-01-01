#include "core/memory/dma_region.h"
// Native portable installations only. The boot device explicitly identifies
// one direct SATA port. Do not probe disks, issue a global reset or change
// another port's command engine. Reuse the boot storage DMA allocation.
#ifndef NATIVE_AHCI_STORAGE_H
#define NATIVE_AHCI_STORAGE_H
#include "core/interrupts/vectors.h"
static int device_irq_start(Device *,UINT16,unsigned,unsigned *);

enum {
    AHCI_GHC=4, AHCI_IS=8, AHCI_PI=12, AHCI_CAP2=36, AHCI_BOHC=40,
    PX_CLB=0, PX_FB=8, PX_IS=16, PX_IE=20, PX_CMD=24, PX_TFD=32,
    PX_SIG=36, PX_SSTS=40, PX_SERR=48, PX_SACT=52, PX_CI=56,
    PX_ST=1, PX_FRE=16, PX_FR=1u<<14, PX_CR=1u<<15,
    PX_ERRORS=0x7d800000, PX_CHANGED=(1u<<22)|(1u<<6)
};
static inline unsigned ahci_base(void){return 0x100+128*ahci.index;}
static inline volatile UINT32 *ahci_reg(unsigned reg){
    return (volatile UINT32 *)(UINTN)(nv.mmio+ahci_base()+reg);
}
static inline UINT32 ahci_get(unsigned reg){return *ahci_reg(reg);}
static inline void ahci_set(unsigned reg,UINT32 v){*ahci_reg(reg)=v;}
static int ahci_stop(void){
    UINT32 cmd=ahci_get(PX_CMD);
    if(cmd==~0u)return 0;
    ahci_set(PX_IE,0);
    ahci_set(PX_CMD,cmd&~PX_ST);
    if(!io_register(ahci_reg(PX_CMD),4,PX_CR,0,hz,ticks_ms(1)))return 0;
    ahci_set(PX_CMD,ahci_get(PX_CMD)&~PX_FRE);
    return io_register(ahci_reg(PX_CMD),4,PX_FR,0,hz,ticks_ms(1));
}
static void ahci_ack(UINT32 status){
    if(status)ahci_set(PX_IS,status);
    reg_set(AHCI_IS,1u<<ahci.index);
}
static int ahci_done(void *ctx){
    (void)ctx;
    UINT32 ci=ahci_get(PX_CI),status=ahci_get(PX_IS);
    if(status&(PX_ERRORS|PX_CHANGED)||ci&~1u)return IO_FAILED;
    if(ci)return IO_PENDING;
    if((ahci_get(PX_TFD)&0xa9)||(ahci_get(PX_SSTS)&15)!=3)return IO_FAILED;
    ahci_ack(status);
    return IO_DONE;
}
// The slot remains reserved through completion, DMA ordering and data copy.
// On a timeout or media change fence the disk for the rest of this boot.
// An uncertain write must never be replayed, even if a late IRQ arrives.
static int ahci_issue(unsigned op,UINT64 lba,unsigned sectors){
    EngineChannel *lease=&nv_io.lease;
    unsigned bytes=op==ATA_IDENTIFY?512:nv.vol.disk.bytes;
    if(!ahci.active||nv.err||channel_busy(lease)||io_busy(&ahci)||
       !bytes||sectors>sizeof(nv.dma->data)/bytes)return 0;
    if(op==ATA_READ_EXT||op==ATA_WRITE_EXT){
        if(!sectors||lba>=nv.vol.disk.blocks||sectors>nv.vol.disk.blocks-lba)return 0;
        if(op==ATA_WRITE_EXT&&(!lab_enabled||nv.stage!=20||lba<binding.first||
                              !lab_range(lba-binding.first,sectors)))return 0;
    }else if(!((op==ATA_IDENTIFY&&sectors==1)||(op==ATA_FLUSH_EXT&&!sectors)))return 0;
    if(ahci_get(PX_CI)||ahci_get(PX_SACT)||(ahci_get(PX_TFD)&0x88)||
       (ahci_get(PX_SSTS)&15)!=3||(ahci_get(PX_IS)&(PX_ERRORS|PX_CHANGED))){
        ahci_set(PX_IE,0);
        nv.err=0x20001;return 0;
    }
    AhciSlot *slot=&nv.dma->sata;
    ahci_build(slot,(UINTN)slot,(UINTN)nv.dma->data,op,lba,sectors,sectors*bytes);
    UINT32 id=channel_begin(lease,channel_deadline(ticks(),5*hz));
    if(!id)return 0;
    UINT64 before=idle_waits;
    dma_publish32(ahci_reg(PX_CI),1);
    int rc=io_irq_probe(ahci_done,NULL,&ahci,&nv_irqs,WAKE_DISK,lease->end);
    nv_waits+=idle_waits-before;
    dma_acquire();
    if(rc!=IO_DONE||slot->list[1]!=sectors*bytes){
        ahci_set(PX_IE,0);
        channel_cancel(lease,id);
        nv.err=rc==IO_TIMEOUT?0x20002:0x20003;
        return 0;
    }
    return channel_retire(lease,id);
}
static const uint8_t *ahci_sector(uint64_t lba){
    if(!ahci_issue(ATA_READ_EXT,lba,1))return NULL;
    nv.read_count++;
    io_batch(&ahci,nv.read_count);
    return nv.dma->data;
}
static int ahci_blocks(int wr,uint32_t rel,unsigned count,uint8_t *buf){
    NvWait w={0};
    if(!nv_reserve(&w))return 0;
    UINT64 lba=binding.first+rel;
    unsigned bytes=nv.vol.disk.bytes,limit=sizeof(nv.dma->data)/bytes;
    while(count){
        unsigned n=count>limit?limit:count;
        if(wr)cp(nv.dma->data,buf,n*bytes);
        if(!ahci_issue(wr?ATA_WRITE_EXT:ATA_READ_EXT,lba,n))break;
        if(!wr){cp(buf,nv.dma->data,n*bytes);nv_bsp_reads++;}
        lba+=n;buf+=n*bytes;count-=n;
        if(n>8){if(io_checkpoint)io_checkpoint(&ahci);}
        else io_batch(&ahci,nv_io.lease.generation);
    }
    return nv_release(&w,!count&&(!wr||ahci_issue(ATA_FLUSH_EXT,0,0)));
}
static int ahci_shutdown(void){
    if(!ahci.active)return 1;
    // Every acknowledged write includes a completed FLUSH CACHE EXT.
    if(!nv_queue_idle()||ahci_get(PX_CI)||ahci_get(PX_SACT)||!ahci_stop())return 0;
    ahci.active=0;
    return 1;
}
// Bus mastering and MSI routing apply to the whole controller. Never
// re-enable DMA into another port's old command list or receive area.
// Never take over an interrupt line that another port is using.
static int ahci_peers(const Device *ctl,int master){
    UINT32 ports=reg_get(AHCI_PI)&~(1u<<ahci.index);
    while(ports){
        unsigned off=0x100+128*__builtin_ctz(ports);
        if(off+128>ctl->length[5]||!cache_mmio(nv.mmio+off,128))return 0;
        if(!master&&((reg_get(off+PX_CMD)&(PX_ST|PX_CR|PX_FRE|PX_FR))||
                     reg_get(off+PX_CI)||reg_get(off+PX_SACT)))return 0;
        if(reg_get(off+PX_IE))return 0;
        ports&=ports-1;
    }
    return 1;
}
static int ahci_start(BootDisk *d){
    Device *ctl=pci_device(nv.pci);
    unsigned span=ahci_base()+128;
    if(!ctl||!ctl->assigned||ctl->id!=nv.id||pci_read(nv.pci,0)!=nv.id||
       pci_read(nv.pci,8)>>8!=0x010601||pci_base(ctl,5)!=nv.mmio||
       pci_read(nv.pci,0x24)!=ctl->bar[5]||ctl->length[5]<span||
       !cache_mmio(nv.mmio,span)||!dma_admit32(nv.pci,nv.dma,sizeof(*nv.dma),0))return 0;
    nv.stage=7;
    UINT16 cmd=pci_read(nv.pci,4);
    if(!(cmd&2))pci_write16(nv.pci,4,cmd|2);
    if(!(pci_read(nv.pci,4)&2)||(reg_get(AHCI_GHC)&0x80000001u)!=0x80000000u||
       !(reg_get(AHCI_PI)&(1u<<ahci.index)))return 0;
    if(reg_get(AHCI_CAP2)&1){
        UINT32 bohc=reg_get(AHCI_BOHC);
        if(bohc==~0u)return 0;
        reg_set(AHCI_BOHC,bohc|2);
        if(!io_register((void *)(UINTN)(nv.mmio+AHCI_BOHC),4,0x13,2,3*hz,ticks_ms(1)))return 0;
    }
    nv.stage=8;
    if(!clock_ready||!ahci_peers(ctl,!!(cmd&4))||
       (ahci_get(PX_SSTS)&15)!=3||ahci_get(PX_SIG)!=0x101||
       ahci_get(PX_CI)||ahci_get(PX_SACT)||!ahci_stop())return 0;
    nv.stage=9;
    if((cmd&6)!=6){
        pci_write16(nv.pci,4,cmd|6);
        if((pci_read(nv.pci,4)&6)!=6)return 0;
    }
    if(!device_irq_start(ctl,VECTOR_NV,1,&nv_irq_mode))return 0;
    queue_addr(ahci_base()+PX_CLB,(UINTN)&nv.dma->sata);
    queue_addr(ahci_base()+PX_FB,(UINTN)nv.dma->sata.received);
    ahci_set(PX_SERR,~0u);
    ahci_ack(ahci_get(PX_IS));
    ahci.active=1;
    dma_publish32(ahci_reg(PX_CMD),ahci_get(PX_CMD)|PX_FRE);
    if(!io_register(ahci_reg(PX_TFD),4,0x88,0,hz,ticks_ms(1)))return 0;
    ahci_set(PX_CMD,ahci_get(PX_CMD)|PX_ST);
    ahci_set(PX_IE,PX_ERRORS|PX_CHANGED|1);
    reg_set(AHCI_GHC,reg_get(AHCI_GHC)|2);
    nv.stage=10;
    if(!ahci_issue(ATA_IDENTIFY,0,1))return 0;
    nv.stage=11;
    d->blocks=ahci_capacity(nv.dma->data,d->bytes);
    if(!d->blocks)return 0;
    d->read_one=ahci_sector;
    nv.stage=13;
    return 1;
}
#endif
