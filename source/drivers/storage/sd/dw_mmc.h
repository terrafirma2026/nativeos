// DesignWare mobile storage host. Keep U-Boot's selected SDHC card,
// voltage, timing, pin mux and clock. Take ownership of the FIFO and IDMAC
// only after the boot read has drained. One 4 KiB descriptor per request.
enum {
    DW_CMD_DONE=4,DW_DATA_DONE=8,DW_AUTO_DONE=1u<<14,
    DW_ERROR=0xbfc3, // includes card detect, response and data errors
    DW_ID_ERROR=0x234,DW_RX=2,DW_TX=1,DW_ID_OWN=1u<<31
};
static struct {
    unsigned status;
    volatile uint32_t seen;
    volatile uintptr_t irq;
    volatile unsigned removed;
} dw;
static void dw_irq(void){
    uint32_t flags=sd_get(0x40)&0xffff,id=sd_get(dw.status)&0x337;
    if(flags)sd_set(0x44,flags);
    if(id)sd_set(dw.status,id);
    if(flags&1)dw.removed=1;
    dw.seen|=flags|(id<<16);
    dw.irq++;
    io_post(1u<<WAKE_CARD);
}
static int dw_start(void){
    unsigned caps=sd_get(0x70),ctrl=sd_get(0);
    if((caps&0x30000)||!(sd_get(4)&1)||!(sd_get(0x10)&1)||
       (sd_get(0x50)&1)||(sd_get(0x2c)>>31)||(sd_get(0x48)&0x80000200)||
       (ctrl&7)||(sd_get(0x80)&1))return 0;
    dw.status=(caps&(1u<<27))?0x90:0x8c;
    sd_set(0x24,0);
    sd_set(dw.status+4,0);
    sd_set(0,6); // FIFO + DMA reset. No reset of the card or clock generator.
    sd_set(0x80,1);
    io_delay(ticks_ms(1));
    if((sd_get(0)&6)||(sd_get(0x80)&1)||!card_route())return 0;
    sd_set(0x14,~0u);
    sd_set(0x4c,(2u<<28)|(127<<16)|128);
    sd_set(0x44,0xffff);
    sd_set(dw.status,0x337);
    sd_set(0x24,DW_ERROR|DW_CMD_DONE|DW_DATA_DONE|DW_AUTO_DONE);
    sd_set(dw.status+4,0x337);
    sd_set(0,(1u<<25)|0x30);
    card_sectors=1ULL<<32; // SDHC/SDXC LBA range, checked against the mounted volume
    return 1;
}
static int dw_result(void *ctx){
    uint32_t seen=dw.seen,want=*(unsigned *)ctx;
    if(dw.removed||(seen&(DW_ERROR|(DW_ID_ERROR<<16))))return IO_FAILED;
    return (seen&want)==want?IO_DONE:IO_PENDING;
}
static int dw_data(unsigned cmd,uint32_t lba,int wr,unsigned count){
    unsigned bytes=512*count;
    unsigned want=DW_CMD_DONE|DW_DATA_DONE|((wr?DW_TX:DW_RX)<<16);
    unsigned op=(1u<<31)|(1u<<29)|(1u<<13)|(wr<<10)|0x340|cmd;
    if(count>1){op|=1u<<12;want|=DW_AUTO_DONE;}
    if(dw.removed||(sd_get(0x50)&1)||(sd_get(0x2c)>>31))return 0;
    dw.seen=0;
    unsigned stride=dw.status==0x90?2:1;
    uint32_t *desc=transfer->desc;
    memset(desc,0,sizeof transfer->desc);
    desc[stride]=bytes;
    desc[2*stride]=(uintptr_t)transfer->data;
    dma_publish32(desc,DW_ID_OWN|0x2c); // first, last, end of ring
    dma_release();
    if(stride==2)sd_set(0x8c,0);
    sd_set(0x88,(uintptr_t)transfer);
    sd_set(0x1c,512);
    sd_set(0x20,bytes);
    if(dw.removed||(sd_get(0x44)&1)||(sd_get(0x50)&1))return 0;
    sd_set(0x80,0x82);
    sd_set(0x28,lba);
    sd_set(0x2c,op);
    int rc=io_irq_probe(dw_result,&want,&sd,&dw.irq,WAKE_CARD,card_dma.end);
    sd_set(0x80,0);
    dma_acquire();
    if(rc==IO_DONE&&!dw.removed&&!(desc[0]&0xc0000000)&&
       !(sd_get(0x30)&0xfdf9a080)&&sd_get(0x5c)==bytes)return 1;
    // Do not recycle a DMA page after failed or ambiguous completion.
    sd_set(0x24,0);
    sd_set(dw.status+4,0);
    sd_set(0,0);
    return 0;
}
