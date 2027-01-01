// Simulated DesignWare MMIO, 32/64-bit IDMAC, IRQ sequencing and shared I/O.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "core/dma.h"
#include "drivers/storage/sd/platform.h"
#define BOARD_DW_MMC
#include "core/interrupts/wake.h"
volatile uint32_t io_notices;
static uint32_t regs[0x100/4];
static _Alignas(4096) uint8_t pool[8192];
static uint8_t disk[512*32];
static unsigned fail,wide,requests;
static const uint64_t hz=1000;
static uint64_t ticks(void){return 1;}
static uint64_t ticks_ms(unsigned n){return n;}
static void arm_log(const char *s){assert(0);}
static void *dma_pages(uint32_t key,unsigned n){assert(!key&&n==2);return pool;}
static uint32_t u32le(const uint8_t *p){uint32_t v;memcpy(&v,p,4);return v;}
static void io_delay(uint64_t n){
    assert(n==1&&regs[0]==6&&regs[0x80/4]==1);
    if(fail!=10)regs[0]=regs[0x80/4]=0;
}
static void *io_slots[WAKE_COUNT];
static int park_on(int (*fn)(void *),void *ctx,void *owner,uint64_t end,uint64_t interval,void **signal){
    assert(0);return 0;
}
static int io_irq_probe(int (*fn)(void *),void *,void *,volatile uintptr_t *,unsigned,uint64_t);
CardHost card;
int card_route(void){return fail!=11;}
#include "drivers/storage/sd/card.h"

static void signal(unsigned ctrl,unsigned dma){
    regs[0x40/4]=ctrl;
    regs[dw.status/4]=dma;
    uintptr_t before=dw.irq;
    card_interrupt();
    assert(dw.irq==before+1&&io_notices==(1u<<WAKE_CARD));
    io_notices=0;
    if(ctrl)assert(regs[0x44/4]==ctrl);
    regs[0x44/4]=0;
    if(dma)assert(regs[dw.status/4]==dma);
}
static int io_irq_probe(int (*probe)(void *),void *ctx,void *owner,volatile uintptr_t *irq,unsigned lane,uint64_t end){
    assert(lane==WAKE_CARD);
    unsigned op=regs[0x2c/4],bytes=regs[8],lba=regs[10],wr=!!(op&1024);
    unsigned multi=bytes>512,stride=wide+1;
    assert(irq==&dw.irq&&end==1001&&probe(ctx)==IO_PENDING);
    assert(channel_live(&card_dma)&&regs[0x88/4]==(uintptr_t)pool);
    assert(regs[0x80/4]==0x82&&regs[7]==512&&bytes<=4096);
    assert((op&63)==(wr?24:17)+multi&&!!(op&4096)==multi);
    assert(transfer->desc[0]==0x8000002c&&transfer->desc[stride]==bytes);
    assert(transfer->desc[2*stride]==(uintptr_t)transfer->data);
    if(wide)assert(!regs[0x8c/4]&&!transfer->desc[5]);
    requests++;
    if(fail==1)return IO_FAILED;
    if(fail==2)signal(1,0);
    if(fail==3)signal(1<<7,0);
    if(fail==4)signal(0,4);
    if(fail>=2&&fail<=4)return probe(ctx);
    assert(lba*512+bytes<=sizeof disk);
    if(wr)memcpy(disk+512*lba,transfer->data,bytes);
    else memcpy(transfer->data,disk+512*lba,bytes);
    if(fail!=5)transfer->desc[0]&=~DW_ID_OWN;
    if(fail==6)transfer->desc[0]|=1u<<30;
    regs[0x5c/4]=bytes-(fail==7);
    regs[0x30/4]=fail==8?1u<<31:0;
    regs[0x2c/4]=0;
    unsigned dma=wr?DW_TX:DW_RX;
    if(requests%2){
        signal(4,dma);
        assert(probe(ctx)==IO_PENDING);
        signal(8,0);
    }else{
        signal(12,0);
        assert(probe(ctx)==IO_PENDING);
        signal(0,dma);
    }
    if(multi){assert(probe(ctx)==IO_PENDING);signal(DW_AUTO_DONE,0);}
    return probe(ctx);
}
static void setup(void){
    memset(regs,0,sizeof regs);
    card=(CardHost){.base=(uintptr_t)regs,.irq=235,.kind=CARD_SDHC};
    regs[1]=regs[4]=1;
    regs[0x70/4]=wide<<27;
    dw=(typeof(dw)){0};
    card_sectors=0;
    channel_quiesce(&card_dma);
}
static void start(void){
    setup();
    assert(card_start()&&regs[0x44/4]==0xffff);
    regs[0x44/4]=0; // W1C
}
int main(void){
    uint8_t data[512*17],readback[sizeof data];
    for(unsigned i=0;i<sizeof data;i++)data[i]=(i*5+i/512)&255;
    for(wide=0;wide<2;wide++){
        fail=requests=0;
        setup();
        regs[0x70/4]|=1<<16;assert(!card_start());
        setup();regs[0x50/4]=1;assert(!card_start());
        setup();regs[4]=0;assert(!card_start());
        setup();regs[0x48/4]=512;assert(!card_start());
        for(fail=10;fail<=11;fail++){setup();assert(!card_start());}
        fail=0;start();
        assert(!strcmp(card_driver(),"DW MMC"));
        regs[0x44/4]=1;
        assert(!card_blocks(1,0,1,data)&&!requests);
        start();
        assert(!card_blocks(1,UINT32_MAX,2,data)&&!card_blocks(1,0,0,data));
        assert(card_blocks(1,2,17,data)&&requests==3);
        assert(card_blocks(0,2,17,readback)&&requests==6);
        assert(!memcmp(data,readback,sizeof data)&&!channel_busy(&card_dma));
        signal(1,0);
        assert(!card_blocks(1,0,1,data)&&requests==6);
        for(fail=1;fail<=8;fail++){
            start();
            memset(readback,0x5a,512);
            assert(!card_blocks(0,2,1,readback)&&!card_sectors&&readback[0]==0x5a);
            assert(channel_busy(&card_dma)&&!channel_live(&card_dma));
            signal(12,DW_RX);
            assert(!card_blocks(1,0,1,data));
        }
    }
    puts("PASS DesignWare SD 32/64-bit DMA, multi-block I/O, IRQ order, unplug, CRC, short transfer and timeout");
}
