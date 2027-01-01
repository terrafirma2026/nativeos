// Short BSC1 messages. Service at most one FIFO per interrupt.
enum { BSC_DONE=2, BSC_TX=16, BSC_RX=32, BSC_ERROR=0x300, BSC_CLEAR=0x30 };
static struct {
    uint8_t data[16];
    unsigned size,pos;
    volatile int result;
} bsc;
static void bsc_stop(int status){
    write32(hw.i2c,BSC_CLEAR);
    write32(hw.i2c+4,BSC_ERROR|BSC_DONE);
    bsc.result=status;
}
static void bsc_start(unsigned address,unsigned bytes,int read){
    uintptr_t base=hw.i2c;
    if(!bytes||bytes>sizeof bsc.data){bsc_stop(-1);return;}
    bsc.pos=0;bsc.size=bytes;bsc.result=0;
    write32(base+4,BSC_ERROR|BSC_DONE);
    write32(base+8,bytes);
    write32(base+12,address);
    __asm__ volatile("dmb oshst":::"memory");
    // I2CEN, ST, INTD, and the interrupt for the selected direction.
    write32(base,0x8180|BSC_CLEAR|(read?0x401:0x200));
}
static void bsc_irq(void){
    uintptr_t base=hw.i2c;
    uint32_t flags=read32(base+4);
    if(flags&BSC_ERROR){bsc_stop(-1);return;}
    unsigned read=read32(base)&1;
    while(bsc.pos<bsc.size&&(flags&(read?BSC_RX:BSC_TX))){
        if(read)bsc.data[bsc.pos]=read32(base+16);
        else write32(base+16,bsc.data[bsc.pos]);
        bsc.pos++;
        flags=read32(base+4);
    }
    if(flags&(BSC_ERROR|BSC_DONE))
        bsc_stop(!(flags&BSC_ERROR)&&bsc.pos==bsc.size?1:-1);
}
