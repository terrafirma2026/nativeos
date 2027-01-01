static inline void pl011_console(uintptr_t p){
    write32(p+0x30,0);
    write32(p+0x24,26);write32(p+0x28,3);
    write32(p+0x2c,0x70);
    write32(p+0x44,0x7ff);
    write32(p+0x30,0x301);
}
static void uart_start(void){
    write32(hw.uart+0x30,0x301);
    write32(hw.uart+0x38,0x50);
}
static int uart_tx(void){return !(read32(hw.uart+24)&32);}
static int uart_rx(void){return !(read32(hw.uart+24)&16);}
static void uart_clear(void){write32(hw.uart+0x44,0x50);}
