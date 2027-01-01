// Fake BARs, command completions and MSI-X table. No hardware is touched.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <efi.h>
#include <efilib.h>
#include "core/engine.h"
#include "core/timers/tsc.h"
#include "core/io.h"
#include "core/interrupts/vectors.h"
#include "drivers/storage/nvme/pair.h"
#define NATIVE_PCI_CONFIG_H
typedef struct { UINT32 key,id,msix,msi; UINT64 length[6]; } Device;
#include "core/cpu/topology.h"
static CpuTopology cpu_topology;
static Device device;
static UINT32 config[64],bar[2048],table[4][4];
static unsigned drop,table_reads;
static UINT64 pci_base(const Device *d,unsigned n){
    assert(d==&device&&n<6);
    return n==0?(UINTN)bar:n==2?(UINTN)table:0;
}
static Device *pci_device(UINT32 key){return key==device.key?&device:NULL;}
static UINT32 pci_read(UINT32 key,unsigned off){
    assert(key==device.key&&off<256);
    table_reads+=off==68;
    return config[off/4];
}
static void pci_write16(UINT32 key,unsigned off,UINT16 val){
    if(off==drop)return;
    unsigned shift=(off&2)*8;
    config[off/4]=(pci_read(key,off)&~(65535u<<shift))|((UINT32)val<<shift);
}
static void pci_write32(UINT32 key,unsigned off,UINT32 val){
    assert(key==device.key&&off<256);
    if(off==drop)return;
    config[off/4]=val;
}
static int cache_dma(const void *p,UINT64 n,int strict){return !strict&&p&&n;}
static int cache_mmio(UINT64 p,UINT64 n){return p&&n;}
static UINT64 nv_irqs,idle_waits;
static void fence(void){__asm__ volatile("mfence":::"memory");}
static void cp(UINT8 *d,const UINT8 *s,UINTN n){memcpy(d,s,n);}
static void zero(UINT8 *p,UINTN n){memset(p,0,n);}
static int selected,worker_busy;
static int mock_read(uint32_t rel,unsigned count,uint8_t *buf);
#define NV_WORKER_IDLE() (!worker_busy)
#define NV_WORKER_SELECTED() selected
#define NV_WORKER_READ(core,r,n,b) mock_read(r,n,b)
#include "drivers/storage/nvme/storage.h"
#include "core/cpu/page.h"
static unsigned worker_count=3;
static int worker_online(unsigned k){return k&&k<=worker_count;}
static int workers_online=14,clock_ready=1;
static UINT32 speed[3][1024],*speed_pages[]={speed[0],speed[1],speed[2]};
#include "core/interrupts/device_irq.h"
#include "core/interrupts/intx_source.h"
static int intx_claim(const Device *d,IntxSource *p,unsigned core,volatile UINT64 *events,
                      volatile UINT32 *status,volatile UINT32 *mask){
    (void)d;(void)p;(void)core;(void)events;(void)status;(void)mask;assert(0);return 0;
}
static int intx_enable(IntxSource *p){(void)p;assert(0);return 0;}
static int intx_release(IntxSource *p){(void)p;assert(0);return 0;}
#include "core/interrupts/routes.h"
static _Alignas(4096) UINT8 pool[3][4096*NV_PAIR_PAGES];
static unsigned allocated,capacity;
static UINT64 pages_get(unsigned n,int low){
    assert(n==NV_PAIR_PAGES&&low&&allocated<=3);
    return allocated<capacity?(UINTN)pool[allocated++]:0;
}
static UINT64 pages_aligned(unsigned n,int low,unsigned align){
    assert(align==1);
    return pages_get(n,low);
}
static void pages_put(UINT64 dma){(void)dma;assert(0);}
#include "core/memory/dma_pages.h"
#include "drivers/storage/nvme/nv_irq.h"

static unsigned answer,fail_at,commands,bad_tag;
static int complete_admin(IoRequest *r){
    assert(r->step==nv_step);
    Cursor *c=&nv.cursor[0];
    volatile UINT32 *cq=nv.dma->q[0].cq[c->head];
    commands++;
    cq[0]=answer;
    cq[2]=c->tail;
    cq[3]=(c->cid+(commands==bad_tag))|(c->phase<<16)|((commands==fail_at)<<17);
    Engine e={ticks(),hz};
    assert(io_resume(r,&e)==IO_PENDING); // A different device woke the CPU.
    nv_irqs++;
    return io_resume(r,&e);
}
static void fixture(void){
    static _Alignas(4096) StoragePages pages;
    zero((UINT8 *)&nv,sizeof nv);
    zero((UINT8 *)&nv_admin,sizeof nv_admin);
    zero((UINT8 *)nv_worker_setup,sizeof nv_worker_setup);
    zero((UINT8 *)&pages,sizeof pages);
    zero((UINT8 *)bar,sizeof bar);
    zero((UINT8 *)config,sizeof config);
    zero((UINT8 *)table,sizeof table);
    device=(Device){.key=1,.msix=64,.id=2,.length={sizeof bar,0,sizeof table}};
    config[0]=device.id;config[1]=6;config[16]=17|(3<<16);config[17]=2;
    nv_io=nv_peer=(NvGroup){0};
    nv.vol.disk.bytes=512;nv.id=device.id;nv.pci=device.key;nv.mmio=(UINTN)bar;nv.stride=4;
    nv.stage=12;nv.started=ticks();nv.ns=7;nv.dma=&pages;nv.cursor[0].phase=1;
    nv_setup_attempted=nv_irq_mode=nv_prepared=allocated=fail_at=bad_tag=commands=0;
    capacity=3;hz=1000000000;io_park=complete_admin;answer=0x30003;
    lab_enabled=1;reg_set(0x1c,1);
    topology_init(&cpu_topology,(CpuLocation){0});
    for(unsigned i=0;i<3;i++){
        topology_add(&cpu_topology,(CpuLocation){.core=i+1,.hardware_id=9+i});
        speed[i][AP_ACK/4]=1;
        speed[i][AP_ID/4]=speed[i][AP_EXPECTED_ID/4]=9+i;
    }
}
static void begin(void){
    nv_prepare_irq();
    assert(nv_prepared==2&&table[0][3]==1);
    nv.stage=9;nvme_events();nv.stage=12;
    assert(nv_negotiate());
    assert(execute_nv(CREATE_CQ,0));
    nv.stage=13;
    assert(execute_nv(CREATE_SQ,0));
    nv.stage=20;
    assert(nv_irq_mode==2&&!table[0][3]);
}
static int mock_read(uint32_t rel,unsigned count,uint8_t *buf){
    assert(rel==42&&count==1&&nv.reserved==4&&!nv_power_idle());
    buf[0]=42;return 1;
}
static void check_routes(void){
    fixture();
    table_reads=0;
    unsigned mode=irq_prepare(&device,VECTOR_WIFI,2,NULL,NULL,NULL,NULL);
    assert(mode==IRQ_MSIX&&table_reads==1);
    for(unsigned i=0;i<2;i++)
        assert(table[i][0]==0xfee00000&&!table[i][1]&&table[i][2]==VECTOR_WIFI&&table[i][3]==1);
    assert(!table[2][0]&&!device_vectors(&device,VECTOR_WIFI,2));
    assert(irq_arm(&device,&mode,2,NULL)&&!table[0][3]&&!table[1][3]);
    assert(table_reads==2);
    drop=66;
    assert(!irq_stop(&device,&mode,NULL)&&mode==IRQ_MSIX);
    drop=0;
    assert(irq_stop(&device,&mode,NULL)&&!mode&&config[16]==(17|(3<<16)));
    assert(device_vectors(&device,VECTOR_WIFI,2)==IRQ_MSIX);
    device.length[2]=31;
    assert(!device_interrupts(&device,IRQ_MSIX,2,1)&&table[0][3]&&table[1][3]);
    assert(device_interrupts(&device,IRQ_MSIX,0,0));
    fixture();config[16]=17;
    assert(!device_vectors(&device,VECTOR_WIFI,2));
    device.msi=80;config[20]=5;
    device.length[2]=0;
    assert(!device_msix_start(&device,VECTOR_GPU,&mode)&&!mode&&config[20]==5);
    device.length[2]=sizeof table;
    assert(device_vectors(&device,VECTOR_WIFI,2)==IRQ_MSI&&!table[0][0]);
    assert(device_interrupts(&device,IRQ_MSI,0,0)&&config[20]==5);
    config[16]|=1u<<31;
    assert(!device_vectors(&device,VECTOR_WIFI,0)&&config[20]==5);
    fixture();device.msi=80;config[20]=5|(1<<16);
    assert(!device_vectors(&device,VECTOR_WIFI,2)&&!table[0][0]);
    config[20]=5;drop=66;
    assert(!device_vectors(&device,VECTOR_WIFI,2)&&!table[0][0]&&config[20]==5);
    drop=88;config[20]=5|(128<<16);config[22]=1;
    assert(!device_vectors(&device,VECTOR_WIFI,0)&&!(config[20]&0x10000));
    drop=0;
    assert(!device_vectors(&device,31,1)&&!device_vectors(&device,255,1));
    puts("PASS shared MSI-X slots, MSI fallback, active routes and dropped PCI writes");
}
static void check_msi(void){
    for(unsigned wide=0;wide<2;wide++){
        fixture();
        device.msix=0;device.msi=64;
        unsigned data=wide?19:18,c=256|(wide<<7)|0x70;
        config[16]=5|(c<<16);config[18]=UINT32_MAX;
        config[data]=0xaaaa1234;config[data+1]=UINT32_MAX;
        assert(device_vectors(&device,VECTOR_NV,1)==1&&config[17]==0xfee00000);
        assert(!wide||!config[18]);
        assert(config[data]==(0xaaaa0000|VECTOR_NV)&&config[data+1]==UINT32_MAX);
        assert((config[16]>>16)==((c&~0x70u)|1));
        assert(!device_vectors(&device,VECTOR_NV,1));
        unsigned mode=IRQ_MSI;
        assert(irq_arm(&device,&mode,1,NULL));
        assert(config[data+1]==UINT32_MAX-1);
        config[16]=5|(c<<16);config[data+1]=3;
        assert(msi_install(device.key,64,c,3,VECTOR_ETHER)&&msi_unmask(device.key,64,c));
        assert(config[17]==0xfee03000&&config[data]==(0xaaaa0000|VECTOR_ETHER)&&config[data+1]==2);
    }
}
int main(void){
    check_routes();
    check_msi();
    fixture();begin();
    assert(!device_queue_vector(&device,0,1)&&!device_queue_vector(&device,1,0));
    speed[0][AP_ID/4]=10;
    assert(!device_queue_vector(&device,1,1)&&!table[1][0]);
    speed[0][AP_ID/4]=speed[0][AP_EXPECTED_ID/4]=255;
    assert(!device_queue_vector(&device,1,1)&&!table[1][0]);
    nv_irq_mode=0;
    assert(storage_irq_stop()&&!nv_prepared&&device_irq_available(&device,NULL));
    assert(!device_queue_vector(&device,1,1));
    puts("PASS PCI IRQ owner validation, dropped teardown, retry and masked route shutdown");
    worker_count=0;fixture();begin();assert(!nv_admin.requested&&!nv_setup_workers());
    worker_count=1;fixture();begin();assert(nv_admin.requested==1&&nv_setup_workers()==1);
    worker_count=3;
    fixture();begin();
    UINT32 (*sq)[16]=nv.dma->q[0].sq;
    assert((sq[0][0]&255)==9&&sq[0][10]==7&&sq[0][11]==0x30003&&!sq[0][6]&&!sq[0][7]);
    assert(sq[1][11]==3&&sq[2][11]==0x10001&&nv_admin.granted==3);
    assert(nv_setup_workers()==3&&commands==9&&allocated==3);
    assert(!nv_setup_workers()&&commands==9);
    for(unsigned i=0;i<3;i++){
        unsigned core=i+1,qid=core+1;
        NvWorkerSetup *p=nv_worker_setup+i;
        assert(p->qid==qid&&p->dma==(UINTN)pool[i]&&p->ns==7);
        assert(p->submit==bar+1024+2*qid&&p->complete==p->submit+1);
        UINT32 *c=sq[3+i*2],*s=sq[4+i*2];
        assert((c[0]&255)==5&&(s[0]&255)==1);
        assert(c[10]==((15<<16)|qid)&&s[10]==c[10]);
        assert(c[11]==((core<<16)|3)&&s[11]==((qid<<16)|1));
        assert(((UINT64)c[7]<<32|c[6])==p->dma+4096&&((UINT64)s[7]<<32|s[6])==p->dma);
        assert(table[core][0]==(0xfee00000u|((i+9)<<12)));
        assert(!table[core][1]&&table[core][2]==VECTOR_QUEUE&&!table[core][3]);
    }
    assert(table[0][0]==0xfee00000u&&table[0][2]==VECTOR_NV&&!table[0][3]);
    selected=1;
    UINT8 buf[512]={0};
    assert(lab_blocks(0,42,1,buf)&&buf[0]==42&&!nv.reserved&&!nv_bsp_reads);
    assert(!lab_blocks(0,LAB_COUNT,1,buf));
    worker_busy=1;assert(!nv_power_idle());worker_busy=0;
    fixture();answer=0x10003;begin();
    assert(nv_setup_workers()==1&&!nv_worker_setup[1].qid);
    fixture();answer=0x30002;begin();assert(nv_setup_workers()==2);
    fixture();capacity=1;begin();assert(nv_setup_workers()==1&&!nv.err);
    fixture();device.length[2]=31;begin();assert(!nv_admin.requested&&commands==2);
    fixture();config[16]=17;begin();assert(!nv_admin.requested&&!nv_setup_workers());
    fixture();device.msix=0;device.msi=80;config[20]=5;
    nv_prepare_irq();assert(nv_prepared==1&&!nv_admin.requested&&config[22]==VECTOR_NV);
    fixture();nv.stride=1024;begin();assert(!nv_admin.requested);
    fixture();config[16]|=1u<<31;config[17]=6;assert(!device_msix_slot(&device,0));
    config[17]=0xfffffffau;assert(!device_msix_slot(&device,3));
    fixture();fail_at=1;begin();assert(!nv.err&&!nv_admin.granted&&!nv_setup_workers());
    fixture();fail_at=5;begin();
    assert(!nv_setup_workers()&&!nv.err&&table[1][3]==1&&!nv_setup_workers()&&commands==5);
    fixture();fail_at=7;begin();
    assert(nv_setup_workers()==1&&!nv.err&&!nv_worker_setup[1].qid&&table[2][3]==1);
    fixture();bad_tag=7;begin();
    assert(!nv_setup_workers()&&nv.err&&!nv_worker_setup[0].qid&&!nv_power_idle());
    fixture();begin();reg_set(0x1c,3);
    assert(!nv_setup_workers()&&nv.err&&commands==3);
    puts("PASS NVMe queue negotiation, MSI-X targets, doorbells, partial grants and isolation");
}
