// AHCI 1.3.1 section 4. One non-NCQ slot, one PRD, all addresses below 4 GiB.
#ifndef NATIVE_AHCI_COMMAND_H
#define NATIVE_AHCI_COMMAND_H
enum { ATA_IDENTIFY=0xec, ATA_READ_EXT=0x25, ATA_WRITE_EXT=0x35, ATA_FLUSH_EXT=0xea };
typedef struct {
    uint32_t list[256];
    uint8_t received[256],command[128];
    uint32_t prd[4];
} AhciSlot;
_Static_assert(offsetof(AhciSlot,received)==1024&&offsetof(AhciSlot,command)==1280&&
               offsetof(AhciSlot,prd)==1408,"AHCI slot alignment");

static uint64_t ahci_capacity(const uint8_t *id,unsigned bytes){
    // ATA IDENTIFY DEVICE words 49, 83, 100-103, 106, 117-118. Require
    // DMA, LBA48 and extended cache flush before authorizing a writable mount.
    uint16_t w106=u16le(id+212);
    if((u16le(id)&0x8000)||(u16le(id+98)&0x300)!=0x300||
       (u16le(id+166)&0xe400)!=0x6400||
       ((w106&0xd000)==0x5000?u32le(id+234)!=bytes/2:bytes!=512))return 0;
    uint64_t count=u64le(id+200);
    return count<=(UINT64_C(1)<<48)?count:0;
}
// The remaining command-list entries, reserved fields and upper address
// words were zeroed at allocation. Only the HBA writes the received area.
static void ahci_build(AhciSlot *slot,uint32_t base,uint32_t data,unsigned op,
                       uint64_t lba,unsigned sectors,unsigned length){
    slot->list[0]=5u|(op==ATA_WRITE_EXT?64u:0u)|(sectors?1u<<16:0u);
    slot->list[1]=0;
    slot->list[2]=base+offsetof(AhciSlot,command);
    uint8_t *f=slot->command;
    f[0]=0x27;f[1]=0x80;f[2]=op;
    f[4]=lba;f[5]=lba>>8;f[6]=lba>>16;
    f[7]=(op==ATA_READ_EXT||op==ATA_WRITE_EXT)?0x40:0;
    f[8]=lba>>24;f[9]=lba>>32;f[10]=lba>>40;
    f[12]=op==ATA_IDENTIFY?0:sectors;f[13]=sectors>>8;
    slot->prd[0]=sectors?data:0;
    slot->prd[3]=length?length-1:0;
}
#endif
