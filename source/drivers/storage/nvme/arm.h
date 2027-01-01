// Boards hand off a single direct-mapped endpoint and a level IRQ.
#include "platform.h"
static inline int storage_nvme(void){return board_nvme.mmio!=0;}
static inline UINT64 nv_first_lba(void){return DATA_LBA;}
static int lab_range(uint64_t lba,unsigned n){
    return persistent==ARM_NVME&&n&&lba<data_blocks&&n<=data_blocks-lba;
}
static inline void nv_rearm_irq(void);
#include "controller.h"
static void nv_prepare_irq(void){reg_set(0x0c,1);}
static inline void nv_rearm_irq(void){
    if(nv_irq_mode)reg_set(0x10,1);
}
static void nvme_events(void){
    nv_irq_mode=board_nvme_start();
    nv_rearm_irq();
}
static const uint8_t *nv_boot_sector(void){
    if(!storage_nvme())return NULL;
    nv.mmio=board_nvme.mmio;
    nv.id=board_nvme.id;
    nv.ns=1;
    nv.vol.disk.bytes=512;
    nv.dma=dma_pages(board_nvme.slot,sizeof(StoragePages)/4096);
    if(!nv.dma)return NULL;
    zero((uint8_t *)nv.dma,sizeof(StoragePages));
    if(!nv_controller_start(&nv.vol.disk))return NULL;
    return storage_sector(0);
}
