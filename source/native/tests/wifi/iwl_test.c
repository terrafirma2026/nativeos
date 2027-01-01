#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drivers/network/wifi/firmware.h"
static void put32(uint8_t *p,unsigned n){
    for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i));
}
int main(void){
    assert(iwl_chunk_size(0x3ffe0,4096)==32);
    assert(iwl_chunk_size(0x40000,8192)==8192);
    assert(iwl_chunk_size(0x40000,0x20000)==0x18000);
    assert(iwl_chunk_size(0,0x50000)==0x20000);
    assert(iwl_chunk_size(0x57ffc,8192)==4);
    assert(iwl_chunk_size(0x58000,20)==20);
    IwlBundle fw;
    uint8_t b[512]={0};
    put32(b+4,0x0a4c5749);put32(b+72,36);
    put32(b+88,27);put32(b+92,4);put32(b+96,2);
    unsigned n=100;
    unsigned address[]={0x404000,0xffffcccc,0x405000,0xaaaabbbb};
    for(unsigned t=19;t<=20;t++)for(unsigned j=0;j<4;j++){
        put32(b+n,t);put32(b+n+4,8);put32(b+n+8,address[j]);n+=16;
    }
    assert(iwl_parse(&fw,b,n)&&fw.init.count[1]==1&&fw.runtime.count[0]==1);
    for(unsigned j=0;j<n;j++)assert(!iwl_parse(&fw,b,j));
    put32(b+n,30);put32(b+n+4,8);put32(b+n+8,0);put32(b+n+12,1u<<12);
    assert(iwl_parse(&fw,b,n+16)&&fw.dqa);
    put32(b+104,~0u);assert(!iwl_parse(&fw,b,n));
    put32(b+104,8);put32(b+108,~0u);assert(!iwl_parse(&fw,b,n));
    const char *path=getenv("IWL_IMAGE");
    if(path){
        FILE *f=fopen(path,"rb");assert(f);
        uint8_t *image=malloc(IWL_SIZE);assert(image);
        assert(fread(image,1,IWL_SIZE,f)==IWL_SIZE&&fgetc(f)==EOF);
        assert(iwl_parse(&fw,image,IWL_SIZE));
        printf("Intel 8265 INIT %u + %u, runtime %u + %u sections\n",fw.init.count[0],fw.init.count[1],fw.runtime.count[0],fw.runtime.count[1]);
        free(image);fclose(f);
    }
    puts("PASS Intel 8265 TLV bounds, CPU and paging separators, malformed lengths");
}
