static inline void arm_serial(unsigned c);
void arm_log(const char *s){
    if(!hw.uart)return;
    uint64_t end=arm_ticks()+hz/10;
    while(*s&&arm_ticks()<end)if(uart_tx())write32(hw.uart,*s++);
}
static void uart_irq(void){
    for(unsigned i=0;i<64&&uart_rx();i++)arm_serial(read32(hw.uart));
    uart_clear();
}
