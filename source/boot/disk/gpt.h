#pragma once
#include "../../filesystem/volume.h"
static int dp_zero(const uint8_t *b,unsigned bytes){
    while(bytes>=8){
        uint64_t word;
        __builtin_memcpy(&word,b,8);
        if(word)return 0;
        b+=8;bytes-=8;
    }
    while(bytes--)if(*b++)return 0;
    return 1;
}
// Both paths validate the same 16 KiB GPT array and check both header CRCs.
// The writer additionally checks reserved fields, MBR and full table equality.
static inline unsigned dp_table(unsigned bytes){return 16384/bytes;}
static int dp_header_valid(const uint8_t *h,uint64_t blocks,unsigned bytes,unsigned backup){
    unsigned tail=dp_table(bytes)+1;
    return h&&same_bytes(h,(const uint8_t *)"EFI PART",8)&&u32le(h+8)==0x10000&&
        u32le(h+12)==92&&u32le(h+16)==gpt_checksum(h,92)&&
        u64le(h+24)==(backup?blocks-1:1)&&u64le(h+32)==(backup?1:blocks-1)&&
        u64le(h+40)>=tail+1&&u64le(h+48)<blocks-tail&&u64le(h+40)<=u64le(h+48)&&
        !dp_zero(h+56,16)&&u64le(h+72)==(backup?blocks-tail:2)&&
        u32le(h+80)==128&&u32le(h+84)==128;
}
