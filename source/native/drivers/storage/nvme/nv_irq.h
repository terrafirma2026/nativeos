// The admin and first I/O queue use vector index 0 on the boot CPU.
// An optional extra pair needs both its own doorbells and an MSI-X slot.
static unsigned nv_prepared;
// Also release a masked route if startup failed before controller ready.
static int storage_irq_stop(void){
    unsigned *mode=nv_prepared?&nv_prepared:&nv_irq_mode;
    if(!irq_stop(pci_device(nv.pci),mode,NULL))return 0;
    nv_irq_mode=IRQ_NONE;
    return 1;
}
#ifdef __i386__
enum { worker_count=0 };
#else
static unsigned nv_setup_attempted;
static NvWorkerSetup nv_worker_setup[NV_PAIR_WORKERS];
#endif
static int nv_doorbell_fits(const Device *d,unsigned core){
    unsigned end=0x1000+(2*(core+1)+1)*nv.stride+4;
    // Only the first two MMIO pages were checked before touching the device.
    // A sparse DSTRD may leave room for the BSP pair only.
    return end<=8192&&end<=d->length[0];
}
static void nv_prepare_irq(void){
    Device *d=pci_device(nv.pci);
    if(!d||d->id!=nv.id||pci_base(d,0)!=nv.mmio)return;
    nv_prepared=irq_prepare(d,VECTOR_NV,1,NULL,NULL,NULL,NULL);
    if(nv_prepared!=IRQ_MSIX)reg_set(0x0c,~0u);
    else if(clock_ready&&worker_count){
        for(unsigned core=1;core<=worker_count&&core<=NV_PAIR_WORKERS;core++){
            if(!nv_doorbell_fits(d,core)||!device_msix_slot(d,core))break;
            nv_admin.requested=core;
        }
    }
}
static void nvme_events(void){
    if(nv.stage!=9||!clock_ready||!nv_prepared)return;
    Device *d=pci_device(nv.pci);
    if(!irq_arm(d,&nv_prepared,1,NULL))return;
    if(nv_prepared==IRQ_MSI)reg_set(0x10,1);
    nv_irq_mode=nv_prepared;
}
#ifndef __i386__
// The boot CPU creates pairs once, before publishing any worker requests.
// Never free a page handed to a controller until queue deletion or reset.
static __attribute__((cold)) int nv_setup_workers(void){
    if(!workers_online||nv_irq_mode!=IRQ_MSIX||nv.stage!=20||nv.err||!lab_enabled||
       !nv_admin.granted||!nv_queue_idle()||nv_setup_attempted)return 0;
    Device *d=pci_device(nv.pci);
    if(!d||d->id!=nv.id||pci_base(d,0)!=nv.mmio)return 0;
    nv_setup_attempted=1; // a rejected SQ may have left an installed CQ
    unsigned count=0;
    for(unsigned core=1;core<=nv_admin.granted&&core<=NV_PAIR_WORKERS;core++){
        if(!nv_doorbell_fits(d,core))break;
        volatile UINT32 *entry=device_queue_vector(d,core,core);
        if(!entry)break;
        UINT64 dma=(UINTN)dma_pages(nv.pci,NV_PAIR_PAGES);
        if(!dma)break;
        zero((UINT8 *)(UINTN)dma,NV_PAIR_PAGES*4096);
        nv_admin.extra=(QueuePages *)(UINTN)dma;
        int ok=execute_nv(CREATE_CQ,core)&&execute_nv(CREATE_SQ,core);
        nv_admin.extra=NULL;
        if(nv.err||reg_get(0x1c)!=1){
            // A bad admin queue or a lost controller invalidates all pairs.
            if(!nv.err)nv.err=0x10001;
            zero((UINT8 *)nv_worker_setup,sizeof nv_worker_setup);
            return 0;
        }
        if(!ok||!msix_unmask(entry))break;
        unsigned qid=core+1;
        UINT64 db=nv.mmio+0x1000+2*qid*nv.stride;
        nv_worker_setup[core-1]=(NvWorkerSetup){
            .dma=dma,.ns=nv.ns,.qid=qid,.per_page=nv_per_page(),
            .submit=(volatile uint32_t *)(UINTN)db,
            .complete=(volatile uint32_t *)(UINTN)(db+nv.stride),
            .status=(const volatile uint32_t *)(UINTN)(nv.mmio+0x1c)
        };
        count++;
    }
    return count;
}
#endif
