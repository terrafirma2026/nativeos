// Simulated command slot and port. No PCI configuration or device access.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <efi.h>
#include <efilib.h>
#include "core/engine.h"
#include "core/timers/tsc.h"
#include "core/io.h"

#define NATIVE_PORTABLE 1
#define NATIVE_PCI_CONFIG_H
typedef struct {UINT32 id,bar[6],assigned;UINT64 length[6];} Device;
static Device *pci_device(UINT32 key){(void)key;return NULL;}
static UINT64 pci_base(const Device *d,unsigned i){return d->bar[i];}
static UINT32 pci_read(UINT32 key,unsigned reg){(void)key;(void)reg;assert(0);return 0;}
static void pci_write16(UINT32 key,unsigned reg,UINT16 v){(void)key;(void)reg;(void)v;assert(0);}
static int device_irq_start(Device *d,UINT16 v,unsigned n,unsigned *m){
    (void)d;(void)v;(void)n;(void)m;assert(0);return 0;
}
static UINT64 nv_irqs,idle_waits;
static int clock_ready;
static void fence(void){__asm__ volatile("mfence":::"memory");}
static void cp(UINT8 *d,const UINT8 *s,UINTN n){memcpy(d,s,n);}
static void zero(UINT8 *p,UINTN n){memset(p,0,n);}
static int cache_dma(const void *p,UINT64 n,int strict){return !strict&&p&&n;}
static int cache_mmio(UINT64 p,UINT64 n){return p&&n;}
static UINT64 pages_get(unsigned n,int low){(void)n;(void)low;assert(0);return 0;}
static void stop(const char *msg){(void)msg;assert(0);}
static void nv_prepare_irq(void){assert(0);}
static void nvme_events(void){assert(0);}
#include "drivers/storage/nvme/storage.h"

enum { OK, TIMEOUT, SHORT_DMA, LOST_LINK, TASK_ERROR, LOST_FLUSH };
static unsigned fault,reads,writes,flushes;
static UINT64 expected;
static int complete(IoRequest *r){
    assert(r->owner==&ahci&&channel_live(&nv_io.lease)&&ahci_get(PX_CI)==1);
    AhciSlot *s=&nv.dma->sata;
    uint8_t *f=s->command;
    assert(s->list[2]==(UINTN)f&&f[0]==0x27&&f[1]==0x80);
    assert(!s->list[1]&&!s->list[3]&&!s->prd[1]&&!s->prd[2]);
    if(f[2]==ATA_FLUSH_EXT){
        assert(s->list[0]==5&&!s->prd[3]&&!s->prd[0]&&!u16le(f+12));
        flushes++;
        if(fault==LOST_FLUSH)return IO_TIMEOUT;
    }else{
        UINT64 lba=(u32le(f+4)&0xffffff)|((UINT64)(u32le(f+8)&0xffffff)<<24);
        unsigned n=u16le(f+12);
        assert(f[7]==0x40&&lba==expected&&n&&n<=sizeof(nv.dma->data)/nv.vol.disk.bytes);
        assert(s->prd[0]==(UINTN)nv.dma->data&&s->prd[3]==n*nv.vol.disk.bytes-1);
        expected+=n;
        if(f[2]==ATA_WRITE_EXT){
            assert(s->list[0]==0x10045&&nv.dma->data[0]==0x5c);
            writes++;
        }else{
            assert(f[2]==ATA_READ_EXT&&s->list[0]==0x10005);
            memset(nv.dma->data,0x7d,n*nv.vol.disk.bytes);
            reads++;
        }
        if(fault==TIMEOUT)return IO_TIMEOUT;
        if(fault==TASK_ERROR)ahci_set(PX_TFD,1);
        if(fault==LOST_LINK)ahci_set(PX_IS,PX_CHANGED);
        s->list[1]=n*nv.vol.disk.bytes-(fault==SHORT_DMA);
    }
    ahci_set(PX_CI,0);
    Engine e={ticks(),1};
    assert(io_resume(r,&e)==IO_PENDING);
    nv_irqs++;
    return io_resume(r,&e);
}
static void fixture(unsigned cause){
    static _Alignas(4096) StoragePages pages;
    static UINT32 abar[1024];
    memset(&nv,0,sizeof nv);
    memset(&pages,0,sizeof pages);
    memset(abar,0,sizeof abar);
    binding.first=UINT64_C(0x123456789abc);binding.count=UINT32_MAX;
    nv_io=nv_peer=(NvGroup){0};
    nv.dma=&pages;nv.mmio=(UINTN)abar;nv.stage=20;
    nv.vol.disk.bytes=512;nv.vol.disk.blocks=binding.first+binding.count;
    ahci.selected=ahci.active=lab_enabled=1;ahci.index=4;
    ahci_set(PX_SSTS,3);
    io_park=complete;hz=1000000;
    reads=writes=flushes=0;fault=cause;
    expected=binding.first;
}
static void identify(void){
    uint8_t id[512]={0};
    id[99]=3;id[167]=0x64;id[204]=1;
    assert(ahci_capacity(id,512)==UINT64_C(1)<<32);
    id[167]=0x44;assert(!ahci_capacity(id,512)); // no extended flush
    id[167]=0x64;id[213]=0x50;id[235]=8;
    assert(!ahci_capacity(id,512)&&ahci_capacity(id,4096)); // 4Kn
    id[213]=0x60;assert(ahci_capacity(id,512)); // 512e
    id[207]=1;assert(!ahci_capacity(id,512)); // beyond LBA48
}
static void shared_controller(void){
    Device d={.length={[5]=4096}};
    reg_set(AHCI_PI,1|(1u<<ahci.index));
    reg_set(0x100+PX_CMD,PX_FRE);
    assert(!ahci_peers(&d,0)&&reg_get(0x100+PX_CMD)==PX_FRE);
    reg_set(0x100+PX_CMD,0);reg_set(0x100+PX_CI,1);
    assert(!ahci_peers(&d,0)&&reg_get(0x100+PX_CI)==1);
    reg_set(0x100+PX_IE,1);
    assert(!ahci_peers(&d,1)&&reg_get(0x100+PX_IE)==1);
    d.length[5]=256;
    assert(!ahci_peers(&d,0));
}
int main(void){
    identify();
    fixture(OK);
    assert(storage_profile()==STORAGE_AHCI&&nv.stage==20&&!storage_nvme());
    assert(!strcmp(storage_name(),"SATA (AHCI)"));
    ahci.selected=0;
    assert(storage_profile()==STORAGE_NVME&&storage_nvme());
    live_mode=1;
    assert(storage_profile()==STORAGE_LIVE&&!storage_nvme());
    assert(!nv_begin(READ_SECTOR,0,1,NULL));
    live_mode=0;ahci.selected=1;
    puts("PASS boot storage identity distinguishes AHCI, portable NVMe and live RAM");
    shared_controller();
    static uint8_t data[sizeof(nv.dma->data)+512];
    memset(data,0x5c,sizeof data);
    assert(!nv_begin(READ_SECTOR,0,1,NULL));
    assert(!lab_blocks(1,UINT32_MAX-1,2,data)&&!writes);
    assert(!ahci_issue(ATA_WRITE_EXT,binding.first-1,1));
    assert(!ahci_issue(ATA_WRITE_EXT,binding.first+binding.count,1));
    assert(lab_blocks(1,0,sizeof data/512,data)&&writes==2&&flushes==1);
    expected=binding.first;
    assert(lab_blocks(0,0,sizeof data/512,data)&&reads==2&&flushes==1);
    assert(data[0]==0x7d&&data[sizeof data-1]==0x7d&&nv_power_idle());
    assert(ahci_shutdown()&&!ahci.active);
    for(unsigned bytes=1024;bytes<=4096;bytes*=2){
        fixture(OK);
        nv.vol.disk.bytes=bytes;
        static uint8_t wide[sizeof(nv.dma->data)+4096];
        unsigned sectors=sizeof(nv.dma->data)/bytes+1;
        memset(wide,0x5c,sizeof wide);
        assert(lab_blocks(1,0,sectors,wide)&&writes==2&&flushes==1);
        expected=binding.first;
        assert(lab_blocks(0,0,sectors,wide)&&reads==2&&wide[sectors*bytes-1]==0x7d);
        assert(ahci_shutdown());
    }
    for(unsigned error=TIMEOUT;error<=LOST_FLUSH;error++){
        fixture(error);
        data[0]=0x5c;
        assert(!lab_blocks(1,0,1,data)&&writes==1&&flushes==(error==LOST_FLUSH));
        assert(nv.err&&channel_draining(&nv_io.lease)&&!nv_power_idle());
        ahci_set(PX_CI,0);
        assert(!lab_blocks(1,0,1,data)&&writes==1&&!ahci_shutdown());
    }
    fixture(OK);
    ahci_set(PX_IS,PX_CHANGED);
    assert(!lab_blocks(1,0,1,data)&&!writes&&nv.err);
    puts("PASS AHCI LBA48, DMA bounds, cache flush, link and timeout isolation");
}
