// Unaligned little-endian fields shared by the installer, boot and USB volumes.
#pragma once
#include <stdint.h>
enum { DISK_MAX_SECTOR=4096 };
static inline int disk_sector_ok(unsigned bytes){
    return bytes>=512&&bytes<=DISK_MAX_SECTOR&&!(bytes&(bytes-1));
}
static inline unsigned disk_mib(unsigned bytes){return 1048576/bytes;}
// Keep the 64 MiB floor and enough clusters for FAT32 plus both FATs.
static inline unsigned disk_min(unsigned bytes){return bytes==512?131072:66560;}
static inline uint16_t u16le(const uint8_t *s){return (uint16_t)(s[0]|s[1]<<8);}
static inline uint32_t u32le(const uint8_t *s){return u16le(s)|((uint32_t)u16le(s+2)<<16);}
static inline uint64_t u64le(const uint8_t *s){return u32le(s)|((uint64_t)u32le(s+4)<<32);}
static inline int same_bytes(const uint8_t *x,const uint8_t *y,unsigned n){
    return !__builtin_memcmp(x,y,n);
}
static inline uint32_t crc_feed(uint32_t crc,const uint8_t *p,unsigned n){
    while(n--){
        crc^=*p++;
        for(int i=0;i<8;i++)crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);
    }
    return crc;
}
// The caller bounds the declared header size before inspecting its CRC.
static inline uint32_t gpt_checksum(const uint8_t *p,unsigned bytes){
    const uint8_t zero[4]={0};
    uint32_t crc=crc_feed(crc_feed(~0u,p,16),zero,4);
    return ~crc_feed(crc,p+20,bytes-20);
}
