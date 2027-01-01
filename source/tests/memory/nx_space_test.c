// Shared NX64 image and identity map checks.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "apps/x64/image.h"
#include "core/memory/identity.h"
static uint64_t host_pml4[512] __attribute__((aligned(4096)));
static uint64_t host_pdpt[512] __attribute__((aligned(4096)));
static uint64_t host_pd[512] __attribute__((aligned(4096)));
static uint64_t host_pt[512] __attribute__((aligned(4096)));
static void host_reset(void){
    memset(host_pml4,0,sizeof host_pml4);memset(host_pdpt,0,sizeof host_pdpt);
    memset(host_pd,0,sizeof host_pd);memset(host_pt,0,sizeof host_pt);
    host_pml4[0]=(uintptr_t)host_pdpt|3;host_pdpt[0]=(uintptr_t)host_pd|3;
    host_pd[2]=(uintptr_t)host_pt|3;
    for(unsigned i=0;i<512;i++)host_pt[i]=(0x400000ULL+i*4096)|3;
}
int main(void){
    static uint8_t base[2*NX_MAX];
    uint8_t file[19]={'N','X','R','1',8,0,8,0,0xc3,8};
    file[17]=9;
    memset(base,0xa5,sizeof base);
    assert(nx_unpack(base,file,sizeof file,8));
    uintptr_t value;
    memcpy(&value,base+NX_MAX,8);
    assert(value==(uintptr_t)(base+8)&&base[8]==0xc3&&!base[9]&&!base[2*NX_MAX-1]);
    assert(!nx_unpack(base,file,sizeof file,9)&&!nx_unpack(base,file,sizeof file,7));
    assert(!nx_unpack(base,file,18,8));
    file[17]=8;assert(!nx_unpack(base,file,sizeof file,8));
    file[17]=10;assert(!nx_unpack(base,file,sizeof file,8));
    file[7]=255;assert(!nx_unpack(base,file,sizeof file,8));
    host_reset();
    assert(identity_code((uintptr_t)host_pml4,0x400000,65536));
    host_pt[15]|=1ULL<<63;
    assert(!identity_code((uintptr_t)host_pml4,0x400000,65536));
    puts("PASS shared image relocation, zero fill, entry, extent and execute permissions");
}
