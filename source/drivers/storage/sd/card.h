static uintptr_t sd;
static uint64_t card_sectors;
static unsigned block_shift;
static EngineChannel card_dma;
// Keep the descriptor and staging page together in the uncached DMA pool.
// A corrupt or timed-out controller can never write to a caller's stack.
typedef struct {uint32_t desc[8];uint8_t pad[4064],data[4096];} CardDma;
static CardDma *transfer;

static inline uint32_t sd_get(unsigned off){return *(volatile uint32_t *)(sd+off);}
static inline void sd_set(unsigned off,uint32_t v){*(volatile uint32_t *)(sd+off)=v;}
static int card_data(unsigned,uint32_t,int,unsigned,uint8_t *);
#include "sdhci.h"
#ifdef BOARD_DW_MMC
#include "dw_mmc.h"
#endif
static inline int card_dw(void){
#ifdef BOARD_DW_MMC
    return card.kind==CARD_SDHC;
#else
    return 0;
#endif
}
static const char *card_driver(void){return card_dw()?"DW MMC":"SDHCI";}
void card_interrupt(void){
#ifdef BOARD_DW_MMC
    if(card_dw()){dw_irq();return;}
#endif
    sdhci_irq();
}
static int card_start(void){
    sd=card.base;
    if(card.kind!=CARD_SD){
        transfer=dma_pages(0,2);
        if(!dma_span32(transfer,sizeof *transfer))return 0;
    }
#ifdef BOARD_DW_MMC
    if(card_dw())return dw_start();
#endif
    return sdhci_start();
}
static int card_data(unsigned cmd,uint32_t arg,int wr,unsigned count,uint8_t *p){
    unsigned bytes=count*512;
    uint32_t ticket=0;
    if(transfer){
        ticket=channel_begin(&card_dma,ticks()+hz);
        if(!ticket)return 0;
        if(wr)memcpy(transfer->data,p,bytes);
    }
    int done;
#ifdef BOARD_DW_MMC
    if(card_dw())done=dw_data(cmd,arg,wr,count);
    else
#endif
    done=sdhci_data(cmd,arg,wr,count,p);
    if(!done){
        if(transfer)channel_cancel(&card_dma,ticket);
        card_sectors=0;
        return 0;
    }
    if(transfer){
        dma_acquire();
        if(!channel_retire(&card_dma,ticket))return 0;
        if(!wr)memcpy(p,transfer->data,bytes);
    }
    return 1;
}
static int card_blocks(int wr,uint32_t first,unsigned count,uint8_t *p){
    if(!p||!count||(uint64_t)first+count>card_sectors)return 0;
    while(count){
        unsigned n=transfer?(count>8?8:count):1;
        unsigned cmd=(wr?24:17)+(n>1);
        if(!card_data(cmd,first<<block_shift,wr,n,p))return 0;
        p+=512*n;first+=n;count-=n;
    }
    return 1;
}
