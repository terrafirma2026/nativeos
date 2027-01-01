// Exercise disk parsing against a disposable GPT disk image in userspace.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "filesystem/volume.h"
static uint8_t scratch[4096],*img;
static uint64_t blocks;
static unsigned sector, reads;
static const uint8_t *one(uint64_t n){
    assert(n<blocks && ++reads<21000);
    return memcpy(scratch,img+n*sector,sector);
}
static Volume boot;
static void run(unsigned expect){
    reads=0;
    unsigned code=check_volume(&boot);
    if(code!=expect){fprintf(stderr,"Got %u expected %u\n",code,expect);abort();}
    if(!code)printf("OK sector=%u native=%u CRC32=%08x reads=%u\n",sector,boot.bytes[1],boot.native_crc,reads);
}
int main(int argc,char **argv){
    assert(argc==3);
    sector=atoi(argv[2]);
    assert(sector==512||sector==4096);
    FILE *f=fopen(argv[1],"rb");assert(f);
    fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
    assert(n>=8388608 && n%sector==0);
    img=malloc(n);assert(img&&fread(img,1,n,f)==(size_t)n);fclose(f);
    blocks=n/sector;
    uint8_t *part=img+2*sector;
    boot.disk=(BootDisk){sector,1,blocks,u64le(part+32),u64le(part+40)-u64le(part+32)+1,{0},one};
    memcpy(boot.disk.guid,part+16,16);
    run(0);
    boot.disk.guid[0]^=1;run(1);boot.disk.guid[0]^=1;
    img[sector+16]^=1;run(1);img[sector+16]^=1;
    part[100]^=1;run(1);part[100]^=1;
    uint8_t *bp=img+sector*boot.disk.first;uint8_t spc=bp[13];
    bp[13]=0;run(2);bp[13]=spc;
    uint8_t *first=bp+boot.data*sector;
    uint8_t orig=first[0];first[0]=0;run(3);first[0]=orig;
    reads=0;boot.next_budget=20000;
    FatWindow w={.base=UINT32_MAX};
    Entry e,dir;
    assert(lookup(&boot,&w,boot.root,DIR_EFI,&e)&&lookup(&boot,&w,e.cluster,DIR_LAB,&dir));
    assert(lookup(&boot,&w,dir.cluster,FILE_NATIVE,&e));
    // The fixture writes Native.efi contiguously. Charge every logical
    // cluster hop, but read each 128-entry FAT window only once.
    unsigned data=(e.bytes+sector-1)/sector,clusters=(data+spc-1)/spc;
    unsigned windows=((e.cluster%128)+clusters+127)/128;
    uint32_t crc=boot.native_crc;
    reads=0;w.base=UINT32_MAX;boot.next_budget=data+clusters;
    assert(check_asset(&boot,&w,e,FILE_NATIVE)&&boot.native_crc==crc&&!boot.next_budget);
    assert(reads==data+windows);
    printf("PASS Native.efi %u clusters, %u FAT reads, %u reads saved\n",clusters,windows,clusters-windows);
    uint8_t *fat=bp+sector*boot.fat+4*e.cluster;
    uint8_t saved[4];memcpy(saved,fat,4);
    memcpy(fat,&e.cluster,4);run(5);
    memset(fat,0,4);run(5);
    // The failed walk ended on the first FAT window. A fresh verification
    // must see the repaired link even when the same Volume is reused.
    memcpy(fat,saved,4);run(0);assert(boot.native_crc==crc);
    free(img);
    puts("PASS wrong GUID, header CRC, table CRC, invalid BPB, missing EFI, FAT cycle and free cluster");
}
