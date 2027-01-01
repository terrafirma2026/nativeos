#include "core/memory/dma_region.h"
// Boot storage. The reference profile pins NVMe LABDATA and the boot ESP.
// Portable installations bind a single GPT/FAT volume on NVMe or SATA.
#ifndef LAB_STORAGE_H
#define LAB_STORAGE_H
#include "core/dma.h"
#include "pair.h"
#include "filesystem/volume.h"
#include "drivers/pci/config.h"
#ifdef NATIVE_PORTABLE
#include "platform/portable.h"
#include "drivers/storage/ahci/command.h"
#define NV_SHARE_AHCI
static struct {unsigned selected,index,active;} ahci;
#else
#include "platform/optiplex.h"
#include "filesystem/labdisk.h"
#endif
extern int ws_mount(void);
extern void ws_disable(void);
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

static inline UINT64 nv_first_lba(void){
#ifdef NATIVE_PORTABLE
    return binding.first;
#else
    return LAB_FIRST;
#endif
}
static inline void nv_rearm_irq(void){}
#define NV_COUNT_IDLE
#include "controller.h"
#ifdef NATIVE_PORTABLE
#include "drivers/storage/ahci/storage.h"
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
    if(!nv_controller_start(d))return;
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
