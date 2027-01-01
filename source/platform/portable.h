// Shared target checks for pre-boot install and post-handoff storage.
// A Live build never obtains a namespace or falls back to the Dell profile.
#ifndef NATIVE_PORTABLE_H
#define NATIVE_PORTABLE_H
#include "../packages/source.h"
#include "../boot/disk/mbr.h"
typedef struct {
    uint8_t magic[8],guid[16];
    uint64_t first,count;
    uint8_t part,mode; // 0 GPT, 1 removable RAM workspace, 2 primary MBR
    uint16_t sector; // Zero in existing 512-byte profiles.
    uint32_t serial,ns,crc; // ns=0 for direct SATA, otherwise NVMe NSID
} NativeProfile;
_Static_assert(sizeof(NativeProfile)==56,"on-disk volume binding");
#include "../filesystem/ram.h"
static NativeProfile binding;
static unsigned live_mode;
int portable_live(void){return live_mode;}
static unsigned seed_size;
static uint8_t seed_data[STORE_LIMIT];
unsigned portable_seed(const uint8_t **out){*out=seed_data;return seed_size;}
static unsigned profile_bytes(const NativeProfile *m){return m->sector?m->sector:512;}
static int profile_valid(const NativeProfile *m){
    unsigned bytes=profile_bytes(m);
    return same_bytes(m->magic,(const uint8_t*)"NATIVE01",8)&&
        !dp_zero(m->guid,16)&&m->part&&m->part<=128&&(m->mode==0||(m->mode==2&&m->part<=4&&bytes==512))&&m->ns!=UINT32_MAX&&
        disk_sector_ok(bytes)&&m->first>=dp_table(bytes)+2&&m->count>=disk_min(bytes)&&m->count<=UINT32_MAX&&m->first<=UINT64_MAX-m->count&&
        m->crc==~crc_feed(~0u,(const uint8_t*)m,offsetof(NativeProfile,crc));
}
static int profile_matches(const BootDisk *d,const NativeProfile *m){
    return profile_valid(m)&&d->bytes==profile_bytes(m)&&m->part==d->part&&
        m->first==d->first&&m->count==d->count&&same_bytes(d->guid,m->guid,16);
}
static int platform_boot_disk(const BootDisk *d){
    return !live_mode&&profile_matches(d,&binding);
}
static int platform_power_allowed(unsigned stage,uint32_t controller){
    (void)stage;(void)controller;
    return 0; // No Dell-specific frequency policy on portable media.
}
static int lab_range(uint64_t rel,unsigned n){
    uint64_t count=live_mode?LIVE_SECTORS:binding.count;
    return n&&rel<count&&n<=count-rel;
}
// Verify both GPT tables and reject aliases, overlaps and read-only targets.
// Recheck the partition label, volume serial and FAT bounds on every boot.
static int portable_gpt(BootDisk *d){
    if(!disk_sector_ok(d->bytes)||d->blocks<disk_min(d->bytes)+2*dp_table(d->bytes)+3||
       d->count<disk_min(d->bytes)||d->count>UINT32_MAX||
       !d->read_one||!d->part||d->part>128||d->first>=d->blocks||d->count>d->blocks-d->first)return 0;
    if(dp_zero(d->guid,16))return 0;
    uint8_t identity[32]; // usable LBA range and disk GUID
    uint32_t want=0;
    for(unsigned copy=0;copy<2;copy++){
        const uint8_t *p=d->read_one(copy?d->blocks-1:1);
        if(!dp_header_valid(p,d->blocks,d->bytes,copy))return 0;
        if(!copy){
            __builtin_memcpy(identity,p+40,sizeof identity);
            want=u32le(p+88);
        }else if(!same_bytes(identity,p+40,sizeof identity)||u32le(p+88)!=want)return 0;
        uint64_t lo=u64le(p+40),hi=u64le(p+48),t=u64le(p+72);
        uint32_t crc=~0u;
        for(unsigned i=0;i<dp_table(d->bytes);i++){
            p=d->read_one(t+i);
            if(!p)return 0;
            crc=crc_feed(crc,p,d->bytes);
            for(unsigned j=0;j<d->bytes/128;j++,p+=128){
                int target=i*(d->bytes/128)+j+1==d->part;
                if(!target&&dp_zero(p,16))continue;
                uint64_t a=u64le(p+32),b=u64le(p+40);
                if(a<lo||b>hi||a>b)return 0;
                if(target){
                    if(u64le(p+48)||!gpt_target(d,p))return 0;
                }else if((a<d->first+d->count&&b>=d->first)||same_bytes(p+16,d->guid,16))return 0;
            }
        }
        if(~crc!=want)return 0;
    }
    return 1;
}
static int portable_mbr(BootDisk *d){
    if(d->bytes!=512||!d->read_one||!d->part||d->part>4)return 0;
    const uint8_t *b=d->read_one(0);
    if(!mbr_valid(b,d->blocks))return 0;
    const uint8_t *e=b+446+16*(d->part-1);
    return e[4]==0xef&&u32le(e+8)==d->first&&u32le(e+12)==d->count&&
        same_bytes(d->guid,(const uint8_t*)"MBR1",4)&&u32le(d->guid+4)==u32le(b+440)&&
        u32le(d->guid+8)==d->part&&u32le(d->guid+12)==d->first;
}
static int portable_layout(BootDisk *d,uint32_t *serial){
    if(!(binding.mode==2?portable_mbr(d):portable_gpt(d)))return 0;
    Volume v={.disk=*d,.next_budget=1};
    const uint8_t *p=fat_open(&v);
    if(!p||p[16]!=2||u32le(p+32)!=d->count||!same_bytes(p+71,(const uint8_t*)"NATIVEOS   ",11))return 0;
    *serial=u32le(p+67);
    return 1;
}
#endif
