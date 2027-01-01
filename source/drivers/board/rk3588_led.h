// The blue activity LED is the only GPIO indicator on the 5 Plus.
// GPIO3_A7 beside it is the headphone amplifier. Use masked writes.
#include "rk3588_gpio.h"
static uintptr_t led_port;
void rk_activity(int on){
    if(led_port)rk_bits(led_port,64,on?64:0);
}
static void led_attach(const void *dt){
    int group=fdt_node_offset_by_compatible(dt,-1,"gpio-leds");
    if(group<0)return;
    int led=fdt_subnode_offset(dt,group,"led");
    if(led_port||arm_count==ARM_DEVICES||!enabled_node(dt,group)||!enabled_node(dt,led)||
       !match(dt,led,"function","indicator")||prop(dt,led,"color")!=3||
       rk_gpio_flags(dt,led,"gpios",3,6)!=0||
       !rk_window(dt,fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-ioc"),0,0xfd5f0000,0x8068)||
       !rk_gpio_live(3)||rk_mux(3,6))return;
    unsigned gate=rk_gpio_gate(3),clock=rk_gpio_bit(3),saved=rk_ungate(gate,clock);
    uintptr_t b=rk_gpio(3);
    RkPinChange change={0};
    if(!rk_clocks(gate,clock)||!rk_gpio_v2(b)||(read32(b+16)&64)||
       !rk_field(&change,b,64,0)||!rk_field(&change,b+8,64,64)){
        rk_pins_undo(&change);
        rk_regate(gate,saved);
        return;
    }
    led_port=b;
    device("Blue activity LED",b,0x088000,0,"GPIO");
}
