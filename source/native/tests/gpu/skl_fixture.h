// Synthetic SKL display engine and 4-lane DP SST sink. Each hardware
// transition happens only between calls to the actual driver.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/gpu/intel/modes.h"

static _Alignas(4096) uint32_t hw[0xc4004/4],snapshot[0xc4004/4];
#define R(addr) hw[(addr)/4]
static const GpuTiming hd={1280,720,74250,1650,1390,1430,750,725,730,3};
static const GpuTiming full50={1920,1080,148500,2640,2448,2492,1125,1084,1089,3};
static uint64_t now;
static unsigned sink_pattern,requests,flips,defers,fail_train,stall,dead;
static void sink_start(void){
    memset(hw,0,sizeof hw);
    sink_pattern=requests=flips=defers=fail_train=stall=dead=0;
    now=1000;
    screen=(Display){NULL,1920,1080,1920,0};
    R(0x45404)=0x50000011;R(0xc4000)=1u<<21;
    R(0x6c05c)=24;R(0x6c058)=3<<6;R(0x6c060)=(1u<<8)|1;
    R(0x46000)=0x080002a1;
    R(0x70008)=0xc0000000;R(0x46140)=0x40000000;
    R(0x70180)=0x84000000;R(0x70188)=120;
    R(0x70190)=(1079u<<16)|1919;R(0x6001c)=(1919u<<16)|1079;
    R(0x7027c)=0x009f0000;R(0x70240)=0x800080a0;
    R(0x60000)=R(0x60004)=(2199u<<16)|1919;
    R(0x6000c)=R(0x60010)=(1124u<<16)|1079;
    R(0x60008)=(2051u<<16)|2007;R(0x60014)=(1088u<<16)|1083;
    R(0x60400)=0x92030006;R(0x60410)=0x21;
    R(0x64100)=0x80000006;R(0x64140)=0x80040300;R(0x64110)=0x23f;
    R(0x60030)=0x7e000000|3460300;R(0x60034)=0x800000;
    R(0x60040)=288358;R(0x60044)=0x80000;
    memcpy(snapshot,hw,sizeof hw);
}
static void aux(int restoring){
    requests++;
    if(dead)return;
    unsigned cmd=R(0x64114),addr=(cmd>>8)&0xfffff,n=(cmd&255)+1;
    unsigned send=(R(0x64110)>>20)&31;
    uint8_t response[17]={0};
    unsigned bytes=1;
    if(defers){response[0]=0x20;defers--;}
    else if((cmd>>28)==9){
        assert(send==4&&n<=16);
        bytes+=n;
        switch(addr){
        case 0:assert(n==15);response[1]=0x12;response[2]=0x14;response[3]=0xc4;break;
        case 0x100:assert(n==7);response[1]=0x0a;response[2]=0x84;break;
        case 0x202:
            assert(n==6);
            if(!fail_train||!sink_pattern||restoring){
                response[1]=response[2]=sink_pattern==1?0x11:0x77;
                response[3]=1;
            }
            break;
        default:assert(0);
        }
    }else{
        assert((cmd>>28)==8&&addr==0x102&&send==4+n);
        unsigned pattern=R(0x64118)>>24;
        assert(!R(0x70008)&&!(R(0x60400)>>28));
        if(pattern==0x21)assert(n==5&&(R(0x64140)&0x700)==0);
        else if(pattern==0x22)assert(n==5&&sink_pattern==1&&(R(0x64140)&0x700)==0x100);
        else assert(!pattern&&n==1&&sink_pattern==2);
        sink_pattern=pattern&3;
    }
    for(unsigned i=0;i<5;i++)R(0x64114+i*4)=0;
    for(unsigned i=0;i<bytes;i++)R(0x64114+(i&~3u))|=(uint32_t)response[i]<<(24-8*(i&3));
    R(0x64110)=0x4000023f|(bytes<<20);
}
static void hardware(int restoring){
    if(R(0x64110)>>31)aux(restoring);
    else R(0x64110)&=~0x52000000u;
    if(!(R(0x64100)>>31))R(0x64100)|=128;
    if(R(0x70008)>>31)R(0x70008)|=1u<<30;
    if(!stall&&(R(0x70008)>>31))R(0x70040)++;
}
