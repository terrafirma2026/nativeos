// RK3588 GPIO v2. Both edges use the bank's single level interrupt.
// Reject banks with foreign IRQ owners. Share one GIC route between NativeOS pins.
#pragma once
#include "rk3588_pins.h"
typedef struct {RkPinChange fields;} RkEdge;
static struct {unsigned pins,gate,irq;} edges[5];
static int rk_gpio_v2(uintptr_t base){
    unsigned v=read32(base+0x78);
    return v==0x01000c2b||v==0x0101157c||v==0x010219c8;
}
// Require the declared controller and pin. Only simple active-high
// and active-low lines are usable here. Never drive an open-drain pad.
static int rk_gpio_flags(const void *dt,int node,const char *key,unsigned bank,unsigned pin){
    const fdt32_t *p=rk_cells(dt,node,key,3);
    if(!p||fdt32_to_cpu(p[1])!=pin||fdt32_to_cpu(p[2])>1||!rk_gpio_node(dt,bank))return -1;
    int b=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(p[0]));
    char name[]="gpio0";name[4]+=bank;
    if(b<0||b!=fdt_path_offset(dt,name)||prop(dt,b,"#gpio-cells")!=2)return -1;
    return fdt32_to_cpu(p[2]);
}
static uintptr_t rk_edge_reg(unsigned bank,unsigned pin){
    return rk_gpio(bank)+4*(pin/16);
}
static inline void rk_edge_mask(unsigned bank,unsigned pin,int mask){
    uintptr_t reg=rk_edge_reg(bank,pin);
    unsigned bit=1u<<(pin&15);
    rk_bits(reg+0x18,bit,mask?bit:0);
    if(mask)rk_bits(reg+0x60,bit,bit);
}
static inline unsigned rk_edge_pending(unsigned bank,unsigned id){
    return edges[bank].irq==id&&edges[bank].pins?
        read32(rk_gpio(bank)+0x50)&edges[bank].pins:0;
}
static inline void rk_edge_stop(RkEdge *edge,unsigned bank,unsigned pin,unsigned irq){
    unsigned pins=edges[bank].pins&~(1u<<pin);
    if(!pins)gic_route(irq,0);
    rk_edge_mask(bank,pin,1);
    rk_pins_undo(&edge->fields);
    edges[bank].pins=pins;
    if(!pins)rk_regate(rk_gpio_gate(bank),edges[bank].gate);
}
static int rk_edge_start(RkEdge *edge,unsigned bank,unsigned pin,unsigned irq){
    if(!rk_gpio_live(bank)||rk_mux(bank,pin))return 0;
    unsigned gate=rk_gpio_gate(bank),clock=rk_gpio_bit(bank),bit=1u<<(pin&15);
    uintptr_t base=rk_gpio(bank),reg=rk_edge_reg(bank,pin);
    unsigned owned=edges[bank].pins;
    if((owned&(1u<<pin))||(owned&&edges[bank].irq!=irq))return 0;
    unsigned saved=rk_ungate(gate,clock);
    if(!rk_clocks(gate,clock)||!rk_gpio_v2(base)||(read32(reg+8)&bit)||
       (read32(base+0x10)&65535)!=(owned&65535)||(read32(base+0x14)&65535)!=(owned>>16))goto release;
    RkPinChange *fields=&edge->fields;
    if(!rk_field(fields,reg+0x18,bit,bit)||!rk_field(fields,reg+0x38,bit,0)||
       !rk_field(fields,reg+0x20,bit,bit)||!rk_field(fields,reg+0x30,bit,bit))goto release;
    rk_bits(reg+0x60,bit,bit);
    if(!rk_field(fields,reg+0x10,bit,bit)||(!owned&&!gic_route(irq,1)))goto release;
    if(!owned){edges[bank].gate=saved;edges[bank].irq=irq;}
    edges[bank].pins=owned|(1u<<pin);
    if(rk_field(fields,reg+0x18,bit,0))return 1;
    edges[bank].pins=owned;
    if(!owned)gic_route(irq,0);
release:
    rk_pins_undo(&edge->fields);
    rk_regate(gate,saved);
    return 0;
}

// Board switches share GPIO1. The IRQ acknowledges only pending pins.
// Each pin gets its own one-shot debounce, even on simultaneous edges.
enum { SENSE_IRQ=310 };
typedef struct RkSense {
    struct RkSense *next;
    void (*sample)(void);
    volatile uint64_t due;
    unsigned pin;
} RkSense;
static RkSense *senses;
static volatile uint64_t sense_due;
static int rk_sense_start(RkSense *line,unsigned pin,void (*sample)(void)){
    RkEdge edge={0};
    if(line->sample||!rk_edge_start(&edge,1,pin,SENSE_IRQ))return 0;
    *line=(RkSense){senses,sample,0,pin};
    senses=line;
    return 1;
}
static inline int rk_sense_irq(unsigned id){
    if(id!=SENSE_IRQ||!senses)return 0;
    unsigned pending=rk_edge_pending(1,id);
    if(!pending)return 1;
    uint64_t due=arm_ticks()+hz/20;
    for(RkSense *s=senses;s;s=s->next)if(pending&(1u<<s->pin)){
        rk_edge_mask(1,s->pin,1);
        s->due=due;
    }
    if(!sense_due)sense_due=due;
    return 1;
}
static void rk_sense_step(void){
    uint64_t now=arm_ticks();
    if(now<sense_due)return;
    sense_due=0;
    for(RkSense *s=senses;s;s=s->next){
        uint64_t due=s->due;
        if(!due)continue;
        if(now<due){
            if(!sense_due||due<sense_due)sense_due=due;
            continue;
        }
        s->due=0;
        rk_edge_mask(1,s->pin,0);
        s->sample();
    }
}
