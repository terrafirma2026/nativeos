// Synthetic firmware-owned mappings. No PCI config, MMIO or privileged instructions.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <efi.h>
#include "filesystem/disk.h"
static uint64_t registers[512] __attribute__((aligned(4096)));
static uint64_t pages[6][512] __attribute__((aligned(4096)));
static uint8_t acpi[128],pool[4096] __attribute__((aligned(4096)));
static const uint8_t *boot_iommu;
static int boot_acpi=1;
static uint64_t pages_get(unsigned n,int low){
    assert(n==1&&!low);return (uintptr_t)pool;
}
enum { MT_UC,MT_WB,MT_UNKNOWN,mapping_types=0 };
static unsigned span_type(int unused,uint64_t a,uint64_t bytes){
    (void)unused;assert(bytes==4096);
    if(a==(uintptr_t)registers)return MT_UC;
    return a>=(uintptr_t)pages&&a<(uintptr_t)pages+sizeof pages?MT_WB:MT_UNKNOWN;
}
static int acpi_valid(const uint8_t *p,unsigned n){
    if(n>sizeof acpi)return 0;
    uint8_t sum=0;
    for(unsigned i=0;i<n;i++)sum+=p[i];
    return !sum;
}
#include "platform/iommu.h"
static EFI_MEMORY_DESCRIPTOR map;
static void start(void){
    dma_units=NULL;dma_count=0;
    iommu_start(&map,sizeof map,sizeof map);
}
static void setup(int amd){
    memset(registers,0,sizeof registers);
    memset(pages,0,sizeof pages);
    memset(acpi,0,sizeof acpi);
    map=(EFI_MEMORY_DESCRIPTOR){.Type=EfiACPIMemoryNVS,.PhysicalStart=(uintptr_t)pages,.NumberOfPages=6};
    memcpy(acpi,amd?"IVRS":"DMAR",4);
    acpi[48]=amd?16:0;acpi[50]=amd?24:16;acpi[4]=48+acpi[50];
    uintptr_t base=(uintptr_t)registers;
    memcpy(acpi+56,&base,8);
    for(unsigned i=0;i<acpi[4];i++)acpi[9]-=i==9?0:acpi[i];
    boot_iommu=acpi;
    if(!amd)registers[0]=0x10;
    start();
    assert(!dma_guard.allows);
}
static void scope(int amd){
    setup(amd);
    unsigned end=acpi[4];
    uint8_t *s=acpi+end;
    acpi[4]+=8;acpi[50]+=8;
    acpi[9]-=16;
    if(amd){
        s[0]=3;s[1]=8;s[4]=4;s[5]=15;
    }else{
        s[0]=1;s[1]=8;s[6]=1;
    }
    for(unsigned i=0;i<8;i++)acpi[9]-=s[i];
    start();
    assert(remapper.eligible&&remap_covers(8)&&!remap_covers(7)&&!remap_covers(16));
    assert(remap_covers(15)==amd);
    acpi[9]+=s[1];s[1]=0;
    if(amd){acpi[9]+=s[4];s[4]=0;}
    start();assert(!remapper.eligible);
}
static int allowed(unsigned bytes){
    return dma_access(0x80000800,(const void *)0x400000,bytes);
}
int main(void){
    start();assert(!dma_guard.allows&&allowed(1));
    boot_acpi=0;start();assert(!allowed(1));boot_acpi=1;
    for(unsigned amd=0;amd<=1;amd++){
        scope(amd);
        setup(amd);
        uint64_t rw=amd?AMD_RW|1:3;
        if(amd){
            registers[0]=(uintptr_t)pages[0];
            registers[3]=1;
            pages[0][8*4]=(uintptr_t)pages[2]|AMD_RW|(3<<9)|3;
        }else{
            registers[1]=(1<<9)|(3ull<<34);
            registers[3]=UINT64_C(3)<<62;
            registers[4]=(uintptr_t)pages[0];
            pages[0][0]=(uintptr_t)pages[1]|1;
            pages[1][16]=(uintptr_t)pages[2]|1;
            pages[1][17]=1;
        }
        start();
        assert(dma_count==1&&!allowed(1));
        pages[2][0]=rw|(amd?0:128);
        assert(allowed(1)&&!allowed(0x40000000));
        pages[2][0]=(uintptr_t)pages[3]|rw|(amd?2<<9:0);
        pages[3][2]=0x400000|rw|(amd?0:128);
        assert(allowed(0x200000)&&!allowed(0x200001));
        assert(!dma_access(0x80000900,(const void *)0x400000,1));
        pages[3][2]=(uintptr_t)pages[4]|rw|(amd?1<<9:0);
        pages[4][0]=0x400000|rw;
        assert(allowed(4096)&&!allowed(4097));
        pages[4][1]=0x401000|rw;
        assert(allowed(8192));
        dma_units[1]=dma_units[0];dma_units[1].root=(uintptr_t)pages[5];
        dma_count=2;assert(!allowed(8192));dma_count=1;
        pages[4][1]&=~(amd?1ull<<62:2ull);
        assert(!allowed(8192));
        pages[4][1]=0x402000|rw;
        assert(!allowed(8192)&&!allowed(0)&&!allowed(4097));
        assert(!dma_access(0x80000800,(void *)0x400000,UINT64_MAX));
        map.Type=EfiConventionalMemory;
        assert(!allowed(1));map.Type=EfiACPIMemoryNVS;
        if(amd)registers[3]|=1ull<<34;
        else registers[4]|=1<<10;
        start();assert(!allowed(1));
        setup(amd);
        if(!amd){
            registers[3]=1ull<<57; // Interrupt remapping active.
            start();assert(!allowed(1));registers[3]=0;
        }
        acpi[9]++;start();assert(!allowed(1));
        acpi[9]+=acpi[50]-1;acpi[50]=0;
        assert(acpi_valid(acpi,acpi[4]));start();assert(!allowed(1));
    }
    puts("PASS VT-d and AMD-Vi handoff, requester, 4 KiB through 1 GiB leaves, cross-page denial, table and mode errors");
}
