// RK3588 GPIO v2. Both edges use the bank's single level interrupt.
// Only claim a bank with no enabled lines. Keep all unrelated pins intact.
#pragma once
#include "rk3588_pins.h"
typedef struct {RkPinChange fields;unsigned gate;} RkEdge;
static uintptr_t rk_edge_reg(unsigned bank,unsigned pin){
    return rk_gpio(bank)+4*(pin/16);
}
static inline void rk_edge_stop(RkEdge *edge,unsigned bank,unsigned pin,unsigned irq){
    uintptr_t reg=rk_edge_reg(bank,pin);
    unsigned bit=1u<<(pin&15);
    gic_route(irq,0);
    rk_bits(reg+0x18,bit,bit);
    rk_bits(reg+0x60,bit,bit);
    rk_pins_undo(&edge->fields);
    rk_regate(rk_gpio_gate(bank),edge->gate);
}
static int rk_edge_start(RkEdge *edge,unsigned bank,unsigned pin,unsigned irq){
    if(!rk_gpio_live(bank)||rk_mux(bank,pin))return 0;
    unsigned gate=rk_gpio_gate(bank),clock=rk_gpio_bit(bank),bit=1u<<(pin&15);
    uintptr_t base=rk_gpio(bank),reg=rk_edge_reg(bank,pin);
    edge->gate=rk_ungate(gate,clock);
    if(!rk_clocks(gate,clock))goto release;
    unsigned v=read32(base+0x78);
    if(v!=0x01000c2b&&v!=0x0101157c&&v!=0x010219c8)goto release;
    if((read32(reg+8)&bit)||read32(base+0x10)||read32(base+0x14))goto release;
    RkPinChange *fields=&edge->fields;
    if(!rk_field(fields,reg+0x18,bit,bit)||!rk_field(fields,reg+0x38,bit,0)||
       !rk_field(fields,reg+0x20,bit,bit)||!rk_field(fields,reg+0x30,bit,bit))goto release;
    rk_bits(reg+0x60,bit,bit);
    if(!rk_field(fields,reg+0x10,bit,bit)||!gic_route(irq,1))goto release;
    if(rk_field(fields,reg+0x18,bit,0))return 1;
    gic_route(irq,0);
release:
    rk_pins_undo(&edge->fields);
    rk_regate(gate,edge->gate);
    return 0;
}
