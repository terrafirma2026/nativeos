#include <stdio.h>
#include <assert.h>
#include "core/memory/pages.h"
#include "core/memory/lines.h"
static uint8_t pool[4096] __attribute__((aligned(4096)));
int main(void){
    LinePage p={pool,0};
    assert(!line_take(&p,0)&&!line_take(&p,UINT32_MAX));
    assert(line_take(&p,72)==pool&&line_take(&p,16)==pool+128);
    assert(!line_take(&p,4096)&&p.used==192);
    assert(line_take(&p,4096-192)==pool+192&&!line_take(&p,1));
    p=(LinePage){pool+1,0};
    assert(!line_take(&p,64));
    assert(!pages_add(0,256)&&!pages_add(UINT64_MAX-4095,2));
    assert(pages_add(0,260)&&pages_add(0x100000000ULL,32));
    assert(!pages_add(0x101000,6)&&managed==36&&available==36);
    uint64_t high=pages_get(16,0),low=pages_get(1,1),tail=pages_get(3,1);
    assert(high==0x100000000ULL&&low==0x100000&&tail==0x101000);
    assert(!pages_get(1,1)&&!pages_get(0,0)&&!pages_put(tail+4096));
    assert(pages_put(low)&&!pages_put(low)&&!pages_get(2,1));
    assert(pages_put(tail)&&pages_get(4,1)==low);
    assert(pages_put(low)&&pages_put(high)&&available==managed);
    assert(!pages_aligned(1,0,0)&&!pages_aligned(1,0,3));
    assert(pages_get(1,0)==high);
    assert(pages_aligned(16,0,16)==high+65536);
    assert(pages_get(15,0)==high+4096);
    assert(pages_put(high)&&pages_put(high+4096)&&pages_put(high+65536)&&available==managed);
    assert(pages_add_dma(0x200000,2));
    assert(pages_get(2,1)==0x200000&&!pages_get(1,1));
    assert(pages_put(0x200000)&&pages_get(32,0)==high&&pages_get(4,0)==low);
    assert(!pages_get(1,0)&&pages_get(2,1)==0x200000);
    puts("PASS dedicated DMA pool, CPU and DMA exhaustion stay independent");
    puts("PASS page pool low-memory exclusions, DMA32, reuse, exhaustion, double free");
}
