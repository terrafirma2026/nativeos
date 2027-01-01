// Preserve boot firmware pinmux, clock and baud rate. RK3588 uses 32-bit APB.
static void uart_start(void){
    write32(hw.uart+12,read32(hw.uart+12)&~128u);
    write32(hw.uart+4,1);
}
static int uart_tx(void){
    return read32(hw.uart+20)&32;
}
static int uart_rx(void){
    return read32(hw.uart+20)&1;
}
static void uart_clear(void){}
