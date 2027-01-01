// SPI0, mode 0. One short full-duplex transaction on active-low CE0.
static struct {
    uint8_t data[16];
    unsigned size;
    volatile int result;
} spi0;
static void spi_stop(int status){
    write32(hw.spi,0x30);
    gpio_write(8,1);
    spi0.result=status;
}
static void spi_start(const uint8_t *data,unsigned bytes){
    if(!bytes||bytes>sizeof spi0.data){spi_stop(-1);return;}
    spi0.result=0;spi0.size=bytes;
    write32(hw.spi,0x30);
    gpio_write(8,0);
    write32(hw.spi,0x80);
    for(unsigned i=0;i<bytes;i++)write32(hw.spi+4,data[i]);
    __asm__ volatile("dmb oshst":::"memory");
    write32(hw.spi,0x280); // Keep TA set, enable DONE interrupt.
}
static void spi_irq(void){
    if(!(read32(hw.spi)&(1<<16)))return;
    for(unsigned i=0;i<spi0.size;i++){
        if(!(read32(hw.spi)&(1<<17))){spi_stop(-1);return;}
        spi0.data[i]=read32(hw.spi+4);
    }
    spi_stop(1);
}
