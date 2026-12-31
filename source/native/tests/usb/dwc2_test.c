// USB device register harness. QEMU's raspi4b DWC2 only models the host.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
enum { OFF,INPUT };
static struct {unsigned phase,due;} usb;
static struct {unsigned usb_irq,usb_vid,usb_pid;} hw={.usb_irq=105};
static struct {const char *driver;} pi_device[1];
static unsigned pi_controller,irqs;
static uint8_t packet[128];
static uint32_t regs[0xc00/4];
static uint32_t usb_read(unsigned off){return regs[off/4];}
static void usb_write(unsigned off,uint32_t v){
    if(off==0x14||off==0x908||off==0xb08)regs[off/4]&=~v;
    else regs[off/4]=v;
}
static void gic_enable(unsigned n){assert(n==105);irqs++;}
static void usb_schedule(unsigned phase,unsigned us){usb.phase=phase;usb.due=us;}
static uint32_t usb_dma(uint8_t *p,unsigned n){
    assert((p==packet||p==packet+64)&&n<=64);
    return 0xc0010000u+(unsigned)(p-packet);
}
static void pi_log(const char *s){(void)s;}
#include "drivers/usb/dwc2_device.h"
static void request(unsigned op,unsigned value,unsigned length,int size){
    uint8_t setup[]={op,op>>8,value,value>>8,0,0,length,length>>8};
    memcpy(packet,setup,8);
    regs[DWC_STATUS/4]=DWC_OUT_IRQ;
    regs[(DWC_OUT+8)/4]=9;
    dwc_device_step();
    if(size<0)assert(usb_read(DWC_IN)&DWC_STALL);
    else{
        assert(!(usb_read(DWC_IN)&DWC_STALL));
        assert(usb_read(DWC_IN+0x10)==((1u<<19)|(unsigned)size));
        assert(usb_read(DWC_IN+0x14)==0xc0010040);
    }
    assert(usb_read(DWC_MASK)==DWC_EVENTS);
}
static void start(void){
    dwc_device_start();
    assert(usb.phase==DWC_ROLE&&usb.due);
    regs[DWC_RST/4]=1u<<31;
    dwc_device_step();
    assert(usb.phase==DWC_RESET&&usb.due);
    regs[DWC_RST/4]=1u<<31;
    dwc_device_step();
    assert(usb.phase==DWC_READY&&!usb.due&&pi_device[0].driver);
}
int main(void){
    regs[0x48/4]=0x15; // host-only
    dwc_device_start();assert(usb.phase==OFF);
    regs[0x48/4]=0x10;
    dwc_device_start();dwc_device_step();
    assert(!usb.due&&!irqs&&!pi_device[0].driver);
    start();
    assert(!irqs&&(usb_read(DWC_CTL)&DWC_DISCONNECT));
    hw.usb_vid=0x1234;hw.usb_pid=0x5678;
    start();
    assert(irqs==1&&!(usb_read(DWC_CTL)&DWC_DISCONNECT));
    request(0x680,0x100,8,8);
    assert(packet[64]==18&&packet[71]==64);
    request(0x900,1,0,-1);
    request(0x500,128,0,-1);
    request(0x500,5,0,0);assert((usb_read(DWC_CFG)>>4&127)==5);
    request(0x680,0x100,255,18);
    assert(usb_word(packet+72)==hw.usb_vid&&usb_word(packet+74)==hw.usb_pid);
    request(0x680,0x200,9,9);
    request(0x680,0x200,255,18);
    assert(usb_word(packet+66)==18&&packet[73]==9&&packet[78]==0xff);
    request(0x680,0x600,10,10);
    request(0x680,0x700,255,18);
    request(0x900,1,0,0);
    request(0x880,0,1,1);assert(packet[64]==1);
    request(0x500,1,0,-1);
    request(0xa81,0,1,1);
    request(0xb01,0,0,0);
    request(0x80,0,2,2);
    request(0x900,0,0,0);
    request(0x900,1,0,0);
    regs[DWC_STATUS/4]=DWC_BUS_RESET|DWC_OUT_IRQ;
    dwc_device_step();
    assert(!control_device.configured&&!control_device.address&&!(usb_read(DWC_CFG)&(127u<<4)));
    puts("PASS DWC2 device role, timeout, idle disconnect, EP0 enumeration, stalls and bus reset");
}
