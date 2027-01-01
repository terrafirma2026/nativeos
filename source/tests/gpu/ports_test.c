// Synthetic Skylake display register image. No PCI or hardware access.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/gpu/intel/ports.h"

static uint32_t hw[0xc4004/4],saved[0xc4004/4];
static const unsigned pin[]={24,21,22,23,25};
static int map[5];
#define REG(at) hw[(at)/4]
static void sample(unsigned mask){
    memcpy(saved,hw,sizeof hw);
    assert(skl_ports((volatile uint8_t *)hw,map)==mask);
    assert(!memcmp(hw,saved,sizeof hw));
}
static void empty_routes(void){
    for(int p=0;p<5;p++)assert(map[p]==-1);
}
static void clear(void){
    memset(hw,0,sizeof hw);
    REG(0x45404)=0x50000000; // PG1 and PG2 actually on
}
static void active(unsigned pipe,unsigned port,unsigned mode){
    REG(0x70008+pipe*0x1000)=0xc0000000;
    REG(0x60400+pipe*0x1000)=0x80000000|(port<<28)|(mode<<24);
    REG(0x64000+port*0x100)=0x80000000;
}
int main(void){
    clear();
    assert(skl_ports(NULL,map)==UINT32_MAX);
    assert(skl_ports((volatile uint8_t *)hw+1,map)==UINT32_MAX);
    assert(skl_ports((volatile uint8_t *)hw,NULL)==UINT32_MAX);
    // Unrelated interrupt sources and firmware straps cannot imply HPD.
    REG(0xc2014)=7;
    REG(0x64000)=1;
    for(unsigned mask=0;mask<32;mask++){
        REG(0xc4000)=~(31u<<21);
        // Ensure all-high MMIO is reserved for failed reads.
        REG(0xc4000)&=~1u;
        for(unsigned p=0;p<5;p++)if(mask&(1u<<p))REG(0xc4000)|=1u<<pin[p];
        sample(mask);empty_routes();
    }
    // A pipe's index need not equal the output's index.
    for(unsigned p=1;p<5;p++)for(unsigned t=0;t<3;t++){
        clear();REG(0xc4000)=1u<<pin[p];
        active(t,p,t);
        sample(1u<<p);
        for(unsigned j=0;j<5;j++)assert(map[j]==(p==j?(int)t:-1));
        REG(0xc4000)=0;sample(0);empty_routes();
        REG(0xc4000)=1u<<pin[p];sample(1u<<p);assert(map[p]==(int)t);
        REG(0x64000+p*0x100)|=1u<<7;sample(1u<<p);empty_routes();
        REG(0x64000+p*0x100)=0;sample(1u<<p);empty_routes();
    }
    clear();REG(0xc4000)=31u<<21;
    active(0,3,2);active(1,1,1);active(2,2,0);
    sample(31);assert(map[3]==0&&map[1]==1&&map[2]==2&&map[4]==-1&&map[0]==-1);
    REG(0x70008)=0x80000000; // enable pending
    REG(0x71008)=0x40000000; // disable pending
    REG(0x62400)=0; // function disabled
    sample(31);empty_routes();
    clear();REG(0xc4000)=1u<<21;
    active(0,1,3);active(1,1,3);
    sample(2);empty_routes();
    // Do not touch gated registers, even if they read as all ones.
    REG(0x70008)=UINT32_MAX;REG(0x45404)=1u<<28;
    sample(2);empty_routes();
    REG(0x45404)=0x50000000;sample(UINT32_MAX);
    clear();REG(0xc4000)=1u<<24;
    REG(0x7f008)=0xc0000000;REG(0x64000)=0x80000000;
    for(unsigned t=0;t<3;t++){
        REG(0x6f400)=0x82000000|((4+t)<<12);
        sample(1);assert(map[0]==(int)t);
    }
    REG(0x6f400)=0x82000000;REG(0x45404)=1u<<28;
    sample(1);assert(map[0]==0);
    REG(0x6f400)=0x82007000;sample(UINT32_MAX);
    assert(map[0]==0); // invalid samples never publish partial results
    REG(0x45404)=0;sample(1);empty_routes();
    REG(0x45404)=UINT32_MAX;sample(UINT32_MAX);
    clear();REG(0xc4000)=1u<<21;
    active(0,1,2);active(1,1,2);sample(UINT32_MAX);
    REG(0x71008)=0;REG(0x64100)=UINT32_MAX;sample(UINT32_MAX);
    REG(0x60400)=UINT32_MAX;sample(UINT32_MAX);
    REG(0x60400)=0xf0000000;sample(UINT32_MAX);
    REG(0xc4000)=UINT32_MAX;sample(UINT32_MAX);
    puts("Skylake HPD: 32 masks, routing, unplug/replug, gated wells and invalid MMIO passed");
}
