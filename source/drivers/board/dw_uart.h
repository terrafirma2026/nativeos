// Preserve boot firmware pinmux, clock and baud rate. RK3588 uses 32-bit APB.
static void uart_start(void){
#ifdef ARM_VIRT_TEST
    write32(hw.uart+0x30,0x301);
    write32(hw.uart+0x38,0x50);
#else
    write32(hw.uart+12,read32(hw.uart+12)&~128u);
    write32(hw.uart+4,1);
#endif
}
static int uart_tx(void){
#ifdef ARM_VIRT_TEST
    return !(read32(hw.uart+24)&32);
#else
    return read32(hw.uart+20)&32;
#endif
}
static int uart_rx(void){
#ifdef ARM_VIRT_TEST
    return !(read32(hw.uart+24)&16);
#else
    return read32(hw.uart+20)&1;
#endif
}
void arm_log(const char *s){
    if(!hw.uart)return;
    uint64_t end=arm_ticks()+hz/10;
    while(*s&&arm_ticks()<end)if(uart_tx())write32(hw.uart,*s++);
}
static void uart_irq(void){
    for(unsigned i=0;i<64&&uart_rx();i++)arm_serial(read32(hw.uart));
#ifdef ARM_VIRT_TEST
    write32(hw.uart+0x44,0x50);
#endif
}
