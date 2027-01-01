#include "core/interrupts/wake.h"
#include "drivers/input/i8042.h"
#include "drivers/board/rtc_cmos.h"
static volatile uint8_t calibrated,refresh;
static volatile uint32_t *local_apic;
static volatile UINTN usb_irqs,wifi_irqs,nv_irqs,audio_irqs,ether_irqs;
static uint64_t idle_waits;
static volatile uint32_t usb_notices[3];
extern void usb_second_irq(void),usb_shared_irq(void);
extern void wifi_irq(void),ether_irq(void),audio_irq(void),disk_irq(void),usb_irq(void),pc_spurious(void);
static uint64_t idt[256] __attribute__((aligned(8)));
extern void mouse_irq(void),keyboard_irq(void),timer_irq(void),rtc_irq(void);
static void irq_gate(unsigned vector,void (*fn)(void)){
    uintptr_t pc=(uintptr_t)fn;
    idt[vector]=(pc&65535)|0x8e0000080000ULL|((uint64_t)(pc>>16)<<48);
}
void pc_irq(unsigned line){
    foreground_irqs++;
    if(line>=16){
        if(line==16||line>=21){usb_notices[line==16?0:line-20]++;usb_irqs++;}
        else if(line==17){nv_irqs++;io_post(WAKE_STORAGE);}
        else if(line==18)audio_irqs++;
        else if(line==19)ether_irqs++;
        else{wifi_irqs++;io_post(1u<<WAKE_WIFI);}
        local_apic[0xb0/4]=0;
        return;
    }
    if(!line){
        if(!calibrated)calibrated=1;
        else if(timers.direct){
            uint64_t now=ordered_time();
            NativeTimer *next=queue_irq(&timers,&now,ticks);
            if(next)pit_next(next);
        }
    }
    else if(line==8){if(rtc_reg(12)&16)refresh=1;}
    else ps_capture();
    if(line>=8)out8(0xa0,32);
    out8(0x20,32);
}
static void pc_input(void){
    irq_gate(VECTOR_WIFI,wifi_irq);
    irq_gate(VECTOR_ETHER,ether_irq);
    irq_gate(VECTOR_AUDIO,audio_irq);
    irq_gate(VECTOR_NV,disk_irq);
    irq_gate(VECTOR_USB_SECOND,usb_second_irq);irq_gate(VECTOR_USB_SHARED,usb_shared_irq);
    irq_gate(VECTOR_USB,usb_irq);irq_gate(VECTOR_SPURIOUS,pc_spurious);
    irq_gate(32,timer_irq);irq_gate(33,keyboard_irq);irq_gate(44,mouse_irq);irq_gate(40,rtc_irq);
    struct __attribute__((packed)){uint16_t last;uintptr_t addr;} table={sizeof idt-1,(uintptr_t)idt};
    __asm__ volatile("lidt %0"::"m"(table));
    out8(0x20,17);out8(0xa0,17);out8(0x21,32);out8(0xa1,40);
    out8(0x21,4);out8(0xa1,2);out8(0x21,1);out8(0xa1,1);
    out8(0x21,255);out8(0xa1,255);
    unsigned ps=ps_start();
    // The RTC update-ended interrupt wakes the idle desktop once per second.
    unsigned mode=rtc_reg(11);
    if(mode!=255){
        out8(0x70,11);out8(0x71,(mode&~0x60)|16);
        rtc_reg(12);
    }
    out8(0x21,ps&1?0xf8:0xfa);out8(0xa1,ps&2?0xee:0xfe);
}
