// Exercise the production GPT, FAT and binding parsers without accessing a disk.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "filesystem/volume.h"
#include "platform/portable.h"

enum { BLOCKS=262144, FIRST=2048, COUNT=131072, LAST=FIRST+COUNT-1, SLOT=128 };
#define SERIAL UINT32_C(0xf7539421)
static const uint8_t esp[16]={0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,
                              0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b};
static BootDisk disk;
static uint8_t headers[2][512],entries[2][32*512],fat[512],scratch[512];
static unsigned calls,fault_at;

// One reused sector, like the preboot reader. No data or non-target volume
// reads are needed. Reject unexpected LBAs instead of returning zeroes.
static const uint8_t *read_one(uint64_t lba){
    const uint8_t *src=NULL;
    if(lba==FIRST)src=fat;
    for(unsigned i=0;i<2;i++){
        uint64_t table=i?BLOCKS-33:2;
        if(lba==(i?BLOCKS-1:1))src=headers[i];
        if(lba>=table&&lba-table<32)src=entries[i]+(lba-table)*512;
    }
    assert(src);
    if(++calls==fault_at)return NULL;
    return memcpy(scratch,src,sizeof scratch);
}
static void put(uint8_t *p,uint64_t v,unsigned bytes){
    for(unsigned j=0;j<bytes;j++,v>>=8)p[j]=(uint8_t)v;
}
static void header_crc(unsigned i){
    put(headers[i]+16,0,4);
    put(headers[i]+16,~crc_feed(~0u,headers[i],92),4);
}
static void seal(void){
    for(unsigned i=0;i<2;i++){
        put(headers[i]+88,~crc_feed(~0u,entries[i],sizeof entries[i]),4);
        header_crc(i);
    }
}
static uint8_t *target(unsigned i){return entries[i]+128*(SLOT-1);}
static void partition(uint8_t *p,uint64_t a,uint64_t b,const uint8_t *guid){
    memcpy(p,esp,16);
    memcpy(p+16,guid,16);
    put(p+32,a,8);put(p+40,b,8);
}
static void layout(void){
    disk=(BootDisk){.bytes=512,.blocks=BLOCKS,.first=FIRST,.count=COUNT,
                    .part=SLOT,.guid={0x42,0x31},.read_one=read_one};
    memset(headers,0,sizeof headers);
    memset(entries,0,sizeof entries);
    memset(fat,0,sizeof fat);
    fault_at=0;
    for(unsigned i=0;i<2;i++){
        uint8_t *h=headers[i];
        memcpy(h,"EFI PART",8);
        put(h+8,0x10000,4);put(h+12,92,4);
        put(h+24,i?BLOCKS-1:1,8);put(h+32,i?1:BLOCKS-1,8);
        put(h+40,34,8);put(h+48,BLOCKS-34,8);
        h[56]=0x77;
        put(h+72,i?BLOCKS-33:2,8);
        put(h+80,128,4);put(h+84,128,4);
        partition(target(i),FIRST,LAST,disk.guid);
        // Both neighbours touch a boundary but do not overlap the target.
        partition(entries[i],34,FIRST-1,(const uint8_t[16]){1});
        partition(entries[i]+128,LAST+1,BLOCKS-34,(const uint8_t[16]){2});
    }
    seal();
    put(fat+11,512,2);fat[13]=1;fat[14]=32;fat[16]=2;
    put(fat+32,COUNT,4);put(fat+36,1024,4);put(fat+44,2,4);
    put(fat+67,SERIAL,4);memcpy(fat+71,"NATIVEOS   ",11);
    put(fat+510,0xaa55,2);
}
static int valid(void){
    calls=0;
    uint32_t serial=0;
    int ok=portable_layout(&disk,&serial);
    assert(serial==(ok?SERIAL:0));
    return ok;
}
static void test_gpt(void){
    layout();assert(valid());
    unsigned reads=calls;
    assert(reads==2*(1+32)+1); // Two GPT copies, one FAT boot sector.
    put(fat+67,SERIAL+1,4);
    uint32_t serial=0;
    assert(portable_layout(&disk,&serial)&&serial==SERIAL+1);
    put(fat+67,SERIAL,4);
    for(fault_at=1;fault_at<=reads;fault_at++)assert(!valid());
    layout();disk.read_one=NULL;assert(!valid());
    layout();disk.bytes=520;assert(!valid());
    layout();disk.blocks=131138;assert(!valid());
    layout();disk.part=0;assert(!valid());
    layout();disk.part=SLOT+1;assert(!valid()&&!calls);
    layout();memset(target(0),0,16);memset(target(1),0,16);seal();assert(!valid());
    layout();disk.part=SLOT-1;assert(!valid());
    layout();disk.guid[0]^=1;assert(!valid());
    layout();disk.first++;assert(!valid());
    layout();disk.count--;assert(!valid());
    layout();disk.count++;assert(!valid());
    layout();disk.count=UINT64_C(1)<<32;assert(!valid());
    layout();disk.first=UINT64_MAX-3;assert(!valid());
    for(unsigned i=0;i<2;i++){
        layout();headers[i][16]^=1;assert(!valid());
        layout();entries[i][123]^=1;assert(!valid());
        layout();headers[i][56]=0;header_crc(i);assert(!valid());
        // Keep all checksums valid when testing the individual invariants.
        static const unsigned field[]={0,8,12,24,32,40,48,56,72,80,84};
        for(unsigned j=0;j<sizeof field/sizeof *field;j++){
            layout();headers[i][field[j]]^=1;header_crc(i);assert(!valid());
        }
    }
    layout();entries[1][123]^=1;seal();assert(!valid());
    layout();memset(disk.guid,0,16);
    for(unsigned i=0;i<2;i++)memset(target(i)+16,0,16);
    seal();assert(!valid());
    // Both copies agree and their CRCs are correct for every bad partition.
    for(unsigned error=0;error<10;error++){
        layout();
        for(unsigned i=0;i<2;i++){
            uint8_t *e=entries[i],*t=target(i);
            switch(error){
            case 0: memcpy(e+16,disk.guid,16);break;
            case 1: put(e+40,FIRST,8);break;
            case 2: put(e+128+32,LAST,8);break;
            case 3: put(e+32,33,8);break;
            case 4: put(e+128+40,BLOCKS-33,8);break;
            case 5: put(e+32,FIRST,8);break;
            case 6: put(t+48,UINT64_C(1)<<60,8);break;
            case 7: t[0]^=1;break;
            case 8: put(headers[i]+48,BLOCKS-33,8);break;
            case 9: put(headers[i]+40,33,8);break;
            }
        }
        seal();assert(!valid());
    }
    puts("PASS portable GPT copies, CRCs, read failures, aliases, overlaps and target identity");
}
static void test_fat(void){
    static const struct {unsigned offset,bytes;uint32_t value;} bad[]={
        {11,2,4096},{13,1,3},{13,1,2},{14,2,0},{16,1,1},{17,2,512},
        {32,4,COUNT-1},{32,4,COUNT+1},{36,4,128},{40,2,0x82},{44,4,1},
        {71,1,'n'},{79,1,'X'},{81,1,0},{510,2,0}
    };
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        layout();put(fat+bad[i].offset,bad[i].value,bad[i].bytes);assert(!valid());
    }
    puts("PASS portable FAT32 geometry, serial, boot signature and exact padded label");
}
static void sign_profile(NativeProfile *p){
    p->crc=~crc_feed(~0u,(const uint8_t *)p,offsetof(NativeProfile,crc));
}
static void test_binding(void){
    layout();
    binding=(NativeProfile){.first=FIRST,.count=COUNT,
                            .part=SLOT,.ns=1,.serial=SERIAL};
    memcpy(binding.magic,"NATIVE01",8);
    memcpy(binding.guid,disk.guid,16);sign_profile(&binding);
    assert(profile_valid(&binding)&&platform_boot_disk(&disk));
    assert(lab_range(0,COUNT)&&lab_range(COUNT-1,1));
    assert(!lab_range(0,0)&&!lab_range(COUNT-1,2)&&!lab_range(UINT64_MAX,1));
    NativeProfile copy=binding;
    copy.serial++;assert(!profile_valid(&copy));
    copy=binding;copy.ns=0;sign_profile(&copy);
    assert(profile_matches(&disk,&copy)); // AHCI binds the same partition identity
    for(unsigned i=0;i<8;i++){
        copy=binding;
        switch(i){
        case 0: copy.magic[0]=0;break;
        case 1: memset(copy.guid,0,16);break;
        case 2: copy.part=0;break;
        case 3: copy.count=131071;break;
        case 4: copy.ns=UINT32_MAX;break;
        case 5: copy.first=UINT64_MAX-10;break;
        case 6: copy.first=33;break;
        case 7: copy.count=UINT64_C(1)<<32;break;
        }
        sign_profile(&copy);assert(!profile_valid(&copy));
    }
    disk.guid[15]++;assert(!platform_boot_disk(&disk));
    layout();disk.part--;assert(!platform_boot_disk(&disk));
    layout();disk.first++;assert(!platform_boot_disk(&disk));
    layout();disk.count++;assert(!platform_boot_disk(&disk));
    layout();disk.bytes=4096;assert(!platform_boot_disk(&disk));
    layout();live_mode=1;
    assert(portable_live()&&!platform_boot_disk(&disk)&&!platform_power_allowed(0,0));
    assert(lab_range(0,LIVE_SECTORS)&&!lab_range(LIVE_SECTORS,1));
    assert(!lab_range(LIVE_SECTORS-1,2)&&!lab_range(UINT64_MAX,1));
    static uint8_t ram[LIVE_SECTORS*512];
    live_ram=ram;live_format(live_ram);
    assert(u16le(ram+11)==512&&ram[13]==4&&u16le(ram+14)==1&&ram[16]==2);
    assert(u16le(ram+17)==512&&u16le(ram+22)==64&&u32le(ram+32)==LIVE_SECTORS);
    assert(!memcmp(ram+43,"NATIVE RAM FAT16   ",19)&&u16le(ram+510)==0xaa55);
    assert(u32le(ram+512)==0xfffffff8&&!memcmp(ram+512,ram+65*512,64*512));
    const uint8_t *seed=NULL;
    assert(portable_seed(&seed)==0&&seed==seed_data);
    puts("PASS portable profile binding and live FAT16 isolation");
}
int main(void){
    assert(~crc_feed(~0u,(const uint8_t *)"123456789",9)==0xcbf43926u);
    test_gpt();test_fat();test_binding();
    return 0;
}
