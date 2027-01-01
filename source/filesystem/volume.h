// Narrow read-only GPT and FAT32 reader. No caller-supplied paths or file data
// on the console. Every sector is bounded to GPT metadata or the boot ESP.
#ifndef LAB_VOLUME_H
#define LAB_VOLUME_H
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t bytes, part;
    uint64_t blocks, first, count;
    uint8_t guid[16];
    const uint8_t *(*read_one)(uint64_t);
} BootDisk;
typedef struct {
    BootDisk disk;
    uint32_t spc, clusters, root, next_budget;
    uint64_t fat, data;
    uint32_t bytes[2],native_crc;
} Volume;

#include "disk.h"
static int gpt_target(const BootDisk *d,const uint8_t *p){
    static const uint8_t esp[16]={0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,
                                 0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b};
    return same_bytes(p,esp,16)&&same_bytes(p+16,d->guid,16)&&
           u64le(p+32)==d->first&&u64le(p+40)==d->first+d->count-1;
}
static int gpt_boot(const BootDisk *d){
    if(!disk_sector_ok(d->bytes)||d->blocks<64||!d->part||!d->count||
       d->first>=d->blocks||d->count>d->blocks-d->first)return 0;
    const uint8_t *p=d->read_one(1);
    if(!p||!same_bytes(p,(const uint8_t *)"EFI PART",8)||u32le(p+8)!=0x10000||
       u64le(p+24)!=1||u64le(p+32)!=d->blocks-1)return 0;
    uint32_t h=u32le(p+12),n=u32le(p+80),size=u32le(p+84),want=u32le(p+88);
    if(h<92||h>d->bytes||n<d->part||n>1024||size!=128)return 0;
    if(gpt_checksum(p,h)!=u32le(p+16))return 0;
    uint64_t start=u64le(p+72),lo=u64le(p+40),hi=u64le(p+48);
    uint32_t len=n*size,ns=(len+d->bytes-1)/d->bytes;
    if(start<2||lo<start||lo-start<ns||hi>=d->blocks-1||
       d->first<lo||d->first+d->count-1>hi)return 0;
    uint32_t crc=~0u;
    unsigned off=(d->part-1)*size;
    for(unsigned i=0;i<ns;i++){
        p=d->read_one(start+i);
        if(!p)return 0;
        unsigned take=len<d->bytes?len:d->bytes;
        crc=crc_feed(crc,p,take);len-=take;
        if(i==off/d->bytes&&!gpt_target(d,p+off%d->bytes))return 0;
    }
    return ~crc==want;
}
static const uint8_t *esp_sector(Volume *v,uint64_t relative){
    if(!v->next_budget||relative>=v->disk.count)return NULL;
    --v->next_budget;
    return v->disk.read_one(v->disk.first+relative);
}
static int cluster_ok(const Volume *v,uint32_t c){return c>=2&&c-2<v->clusters;}
static const uint8_t *fat_open(Volume *v){
    const uint8_t *p=esp_sector(v,0);
    if(!p||u16le(p+510)!=0xaa55||u16le(p+11)!=v->disk.bytes||
       u16le(p+17)||u16le(p+19)||u16le(p+22)||u16le(p+42))return 0;
    uint32_t r=u16le(p+14),nf=p[16],fs=u32le(p+36),total=u32le(p+32);
    uint32_t flags=u16le(p+40),active=(flags&128)?(flags&15):0;
    v->spc=p[13];v->root=u32le(p+44);
    v->data=r+(uint64_t)nf*fs;
    v->fat=r+(uint64_t)active*fs;
    if(!r||!nf||nf>2||active>=nf||!fs||!v->spc||v->spc>128||
       (v->spc&(v->spc-1))||total>v->disk.count||v->data>=total)return 0;
    v->clusters=(total-v->data)/v->spc;
    return v->clusters>=65525&&v->clusters<=0x0fffffee&&
           (uint64_t)fs*v->disk.bytes/4>=v->clusters+2&&cluster_ok(v,v->root)?p:NULL;
}
// read_one reuses its DMA buffer. Keep a private 512-byte window only for
// this verification, including on disks with larger logical sectors.
typedef struct {uint32_t base;uint8_t data[512];} FatWindow;
static uint32_t next_cluster(Volume *v,FatWindow *w,uint32_t c){
    if(!cluster_ok(v,c)||!v->next_budget)return 0;
    uint32_t offset=c*4,base=offset&~511u;
    if(w->base!=base){
        const uint8_t *p=esp_sector(v,v->fat+base/v->disk.bytes);
        if(!p)return 0;
        __builtin_memcpy(w->data,p+base%v->disk.bytes,sizeof w->data);
        w->base=base;
    }else --v->next_budget; // Keep the original logical traversal bound.
    return u32le(w->data+(offset-base))&0x0fffffff;
}
static const uint8_t *cluster_sector(Volume *v,uint32_t c,unsigned i){
    if(!cluster_ok(v,c)||i>=v->spc)return NULL;
    return esp_sector(v,v->data+(uint64_t)(c-2)*v->spc+i);
}
static int lab_long_name(const uint8_t *p){
    static const uint8_t positions[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    const char *name="OPTIPLEXLAB";
    if(p[0]!=0x41||p[12]||u16le(p+26))return 0;
    for(int i=0;i<13;i++){
        unsigned ch=u16le(p+positions[i]);
        if(ch>='a'&&ch<='z')ch-=32;
        if(ch!=(i<11?(unsigned)name[i]:i==11?0u:65535u))return 0;
    }
    return 1;
}
static uint8_t alias_sum(const uint8_t *p){
    uint8_t sum=0;
    for(int i=0;i<11;i++)sum=((sum>>1)|(sum<<7))+p[i];
    return sum;
}
typedef struct {uint32_t cluster,bytes;} Entry;
enum FileId {DIR_EFI,DIR_LAB,FILE_MENU,FILE_NATIVE};
static int lookup(Volume *v,FatWindow *w,uint32_t dir,enum FileId id,Entry *out){
    static const char names[][12]={"EFI        ","","MENU    EFI","NATIVE  EFI"};
    int check=-1;
    for(unsigned hops=0;hops<64&&cluster_ok(v,dir);hops++){
        for(uint32_t i=0;i<v->spc;i++){
            const uint8_t *sector=cluster_sector(v,dir,i);
            if(!sector)return 0;
            for(unsigned pos=0;pos<v->disk.bytes;pos+=32){
                const uint8_t *p=sector+pos;
                if(!p[0])return 0;
                if(p[0]==0xe5){check=-1;continue;}
                if(p[11]==15){check=lab_long_name(p)?p[13]:-1;continue;}
                int match=id==DIR_LAB?check==alias_sum(p):
                    same_bytes(p,(const uint8_t *)names[id],11);
                check=-1;
                if(!match||(p[11]&8)||!!(p[11]&16)!=(id<=DIR_LAB))continue;
                out->cluster=((uint32_t)u16le(p+20)<<16)|u16le(p+26);
                out->bytes=u32le(p+28);
                return cluster_ok(v,out->cluster);
            }
        }
        dir=next_cluster(v,w,dir);
    }
    return 0;
}
// Only fingerprint Native.efi. Validate the other two known assets by header.
static int check_asset(Volume *v,FatWindow *w,Entry e,enum FileId id){
    uint32_t left=e.bytes,crc=~0u,c=e.cluster;
    if(left<8||(id==FILE_NATIVE&&left>4*1024*1024)||
       left>(uint64_t)v->clusters*v->spc*v->disk.bytes)return 0;
    while(left){
        for(unsigned i=0;i<v->spc&&left;i++){
            const uint8_t *p=cluster_sector(v,c,i);
            if(!p)return 0;
            if(left==e.bytes){
                if(p[0]!='M'||p[1]!='Z')return 0;
                if(id==FILE_MENU)return 1;
            }
            unsigned take=left<v->disk.bytes?left:v->disk.bytes;
            crc=crc_feed(crc,p,take);left-=take;
        }
        c=next_cluster(v,w,c);
        if(left?!cluster_ok(v,c):c<0x0ffffff8)return 0;
    }
    v->native_crc=~crc;
    return 1;
}
static inline unsigned check_volume(Volume *v){
    v->next_budget=20000;
    if(!gpt_boot(&v->disk))return 1;
    if(!fat_open(v))return 2;
    FatWindow w;
    w.base=UINT32_MAX;
    Entry e,dir;
    if(!lookup(v,&w,v->root,DIR_EFI,&e)||!lookup(v,&w,e.cluster,DIR_LAB,&dir))return 3;
    for(unsigned i=0;i<2;i++){
        enum FileId id=(enum FileId)(FILE_MENU+i);
        if(!lookup(v,&w,dir.cluster,id,&e)||!check_asset(v,&w,e,id))return 4+i;
        v->bytes[i]=e.bytes;
    }
    return 0;
}
#endif
