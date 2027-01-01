// Exercise actual PL330 bytecode and GIC delivery on QEMU's Zynq model.
// A RAM word substitutes for the peripheral FIFO. This does not test pacing.
#include <stdint.h>
static inline uint32_t read32(uintptr_t a){return *(volatile uint32_t *)a;}
static inline void write32(uintptr_t a,uint32_t v){*(volatile uint32_t *)a=v;}
#include "drivers/dma/pl330.h"
static Pl330 dma;
static _Alignas(64) uint8_t program[64];
static uint32_t samples[8192],fifo;
static void report(const char *s){
    register unsigned op __asm__("r0")=4;
    register const char *text __asm__("r1")=s;
    __asm__ volatile("svc 0x123456":"+r"(op),"+r"(text)::"memory");
}
__attribute__((noreturn)) static void finish(unsigned code){
    register unsigned op __asm__("r0")=0x20;
    unsigned result[2]={0x20026,code};
    register unsigned *args __asm__("r1")=result;
    __asm__ volatile("svc 0x123456"::"r"(op),"r"(args):"memory");
    __builtin_unreachable();
}
#define check(x) do{if(!(x)){report("FAIL " #x "\n");finish(1);}}while(0)
static void transfer(unsigned bytes,unsigned in){
    check(pl330_start(&dma,program,samples,bytes,(uintptr_t)&fifo,in,in,1));
    check(!pl330_start(&dma,program,samples,bytes,(uintptr_t)&fifo,in,in,1));
    __asm__ volatile("dsb sy; wfi":::"memory");
    unsigned irq=read32(0xf8f0010c);
    check(irq==46);
    check(pl330_irq(&dma)&&dma.result==1);
    write32(0xf8f00110,irq);
    check(pl330_end(&dma,0)&&!channel_busy(&dma.channel));
}
void test(void){
    write32(0xf8f01000,1);
    write32(0xf8f01104,3u<<13);
    write32(0xf8f00104,255);
    write32(0xf8f00100,1);
    check(pl330_open(&dma,0xf8003000));
    for(unsigned i=0;i<8192;i++)samples[i]=i+123;
    transfer(sizeof samples,0);
    check(fifo==8191+123);
    transfer(257*32,0);
    check(fifo==257*8-1+123);
    fifo=0x1234abcd;
    transfer(sizeof samples,1);
    for(unsigned i=0;i<8192;i++)check(samples[i]==fifo);
    report("PASS PL330 sequencer, 1024 and 257 bursts, TX, RX, GIC and reuse\n");
    finish(0);
}
__asm__(".section .text.start,\"ax\"\n.global _start\n_start:\ncpsid if\nmov sp,#0x1000000\nb test\n.previous");
