// Synthetic register banks. No physical pin or RNG access in this test.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static uint32_t gpio[48],rng[10];
static struct {uintptr_t gpio,rng;unsigned act_pin,act_low;} hw;
static unsigned words;
static uint32_t read32(uintptr_t reg){
    if(reg==(uintptr_t)&rng[8])words++;
    return *(uint32_t *)reg;
}
static void write32(uintptr_t reg,uint32_t v){*(uint32_t *)reg=v;}
#include "../../drivers/board/entropy_rng200.h"
#include "../../drivers/board/gpio_bcm2711.h"

int main(void){
    assert(rng_transaction(9)==9&&!words);
    hw.rng=(uintptr_t)rng;
    rng[0]=0x4000;
    rng_start();
    assert(rng[0]==0x4001&&rng[4]==UINT32_MAX);
    assert(rng_transaction(9)==9&&!words);
    rng[9]=1;rng[8]=42;
    const uint32_t fault[]={0x20,0x40000000u,0x80000000u};
    for(unsigned i=0;i<3;i++){
        rng[6]=fault[i];
        assert(rng_transaction(9)==9&&!words);
    }
    rng[6]=0;
    assert(rng_transaction(9)==(42^9)&&words==1);
    puts("PASS RNG200 startup, absent, empty, failed and available FIFO");

    hw.gpio=(uintptr_t)gpio;
    gpio[1]=~0u;
    gpio_function(14,4);gpio_function(15,4);
    assert(gpio[1]==((~0u&~(63u<<12))|(36u<<12)));
    pi_activity(1);assert(!gpio[8]&&!gpio[11]);
    hw.act_pin=42;
    pi_activity(1);assert(gpio[8]==1024&&!gpio[11]);
    gpio[8]=0;hw.act_low=1;
    pi_activity(1);assert(gpio[11]==1024&&!gpio[8]);
    puts("PASS GPIO pin isolation and both ACT LED polarities");
}
