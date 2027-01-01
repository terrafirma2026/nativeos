// BCM2711 GPIO function selection and atomic bank set/clear.
static void gpio_function(unsigned pin,unsigned mode){
    uintptr_t reg=hw.gpio+4*(pin/10);
    unsigned shift=3*(pin%10);
    write32(reg,(read32(reg)&~(7u<<shift))|(mode<<shift));
}
static void gpio_write(unsigned pin,int high){
    write32(hw.gpio+(high?0x1c:0x28)+4*(pin/32),1u<<(pin%32));
}
void pi_activity(int on){
    if(hw.act_pin)gpio_write(hw.act_pin,on^hw.act_low);
}
