static inline __attribute__((target("general-regs-only"))) unsigned char in8(unsigned short port){
    unsigned char v;
    __asm__ volatile("inb %w1,%0":"=a"(v):"d"(port));
    return v;
}
static inline __attribute__((always_inline)) void out8(unsigned short port,unsigned char v){
    __asm__ volatile("outb %0,%w1"::"a"(v),"d"(port));
}
typedef struct {uint8_t status,data;} InputByte;
static volatile InputByte ps_input[256];
static volatile uint8_t ps_head,ps_tail;
// One CPU produces these bytes in IRQ context. Decode only in the foreground.
__attribute__((target("general-regs-only"))) void ps_capture(void){
    uint8_t status=in8(0x64);
    if(status&1){
        uint8_t byte=in8(0x60),next=ps_tail+1;
        if(next!=ps_head){ps_input[ps_tail]=(InputByte){status,byte};ps_tail=next;}
    }
}
static int ps_write(unsigned port,unsigned byte){
    for(unsigned i=0;i<65536;i++)if(!(in8(0x64)&2)){out8(port,byte);return 1;}
    return 0;
}
static int ps_read(void){
    for(unsigned i=0;i<65536;i++)if(in8(0x64)&1)return in8(0x60);
    return -1;
}
static unsigned ps_start(void){
    if(in8(0x64)==255)return 0;
    if(!ps_write(0x64,0xad)||!ps_write(0x64,0xa7))return 0;
    for(unsigned i=0;i<32&&(in8(0x64)&1);i++)in8(0x60);
    ps_write(0x64,0x20);
    int config=ps_read();
    if(config<0||!ps_write(0x64,0x60)||!ps_write(0x60,(config&~0x33)|0x43))
        return 0;
    ps_write(0x64,0xae);ps_write(0x64,0xa8);
    unsigned keyboard=ps_write(0x60,0xf4)&&ps_read()==0xfa;
    unsigned mouse=ps_write(0x64,0xd4)&&ps_write(0x60,0xf4)&&ps_read()==0xfa;
    if(mouse){
        panel.pointer=1;
        output_center(&panel.mx,&panel.my);
    }
    return keyboard|(mouse<<1);
}
#include "ps2.h"
static inline void ps_service(void){
    unsigned limit=ps_tail;
    while(ps_head!=limit){
        InputByte b=ps_input[ps_head++];
        if(b.status&192)continue;
        if(b.status&32)mouse_byte(b.data);else key_byte(b.data);
    }
}
