#pragma once
#include <stdint.h>
enum { LIVE_SECTORS=65536 };
static uint8_t *live_ram;
static inline int live_blocks(int write,uint32_t lba,unsigned n,uint8_t *buffer){
    if(!live_ram||!buffer||!n||lba>=LIVE_SECTORS||n>LIVE_SECTORS-lba)return 0;
    uint8_t *block=live_ram+lba*512;
    if(write)__builtin_memcpy(block,buffer,n*512);
    else __builtin_memcpy(buffer,block,n*512);
    return 1;
}
// Construct an empty 32 MiB FAT16 volume in owner-allocated RAM only.
// FatFs creates the workspace directory and validates the result.
static void live_format(uint8_t *p){
    // The caller has zeroed all pages. 1 reserved sector, two FATs of
    // 64 sectors each, 512 root entries and four sectors per cluster.
    p[0]=0xeb;p[1]=0x3c;p[2]=0x90;
    for(int i=0;i<8;i++)p[3+i]="NATIVEOS"[i];
    p[12]=2;p[13]=4;p[14]=1;p[16]=2;p[18]=2;p[21]=0xf8;p[22]=64;
    p[24]=32;p[26]=64;p[34]=1;p[36]=0x80;p[38]=0x29;
    for(int i=0;i<19;i++)p[43+i]="NATIVE RAM FAT16   "[i];
    p[510]=0x55;p[511]=0xaa;
    for(int i=1;i<=65;i+=64){
        uint8_t *fat=p+i*512;
        fat[0]=0xf8;fat[1]=fat[2]=fat[3]=0xff;
    }
}
static inline int live_mount(uint8_t *pages){
    extern int ws_mount(void);
    live_ram=pages;
    live_format(pages);
    return ws_mount();
}
