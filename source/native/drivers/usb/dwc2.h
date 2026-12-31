// One OTG controller, one role selected at boot. USB-A uses separate xHCI.
#include "drivers/usb/config.h"
PiHid pi_hid;
enum { OFF,DEBOUNCE,RESET,RECOVER,FIRST,ADDRESS,ADDRESSED,DEVICE,CONFIG,SIZE,
       SET_CONFIG,PROTOCOL,READY,INPUT };
static struct {
    volatile unsigned event;
    unsigned phase,stage,speed,address,packet,length,offset,pid;
    uint64_t due;
    UsbInterface iface;
    uint8_t data[1024];
} usb;
static uint8_t packet[1024] __attribute__((aligned(64)));
static uint32_t usb_read(unsigned off){return read32(hw.usb+off);}
static void usb_write(unsigned off,uint32_t value){write32(hw.usb+off,value);}
static void usb_schedule(unsigned phase,uint64_t us){
    usb.phase=phase;usb.due=pi_ticks()+hz*us/1000000;
}
static uint32_t usb_dma(uint8_t *p,unsigned bytes){
    for(unsigned k=0;k<bytes;k+=64)__asm__ volatile("dc civac,%0"::"r"(p+k):"memory");
    __asm__ volatile("dsb sy":::"memory");
    return (uint32_t)(uintptr_t)p|0xc0000000u;
}
static int dwc_dma_range(uint8_t *p,unsigned n){
    return (uintptr_t)p<0x40000000u&&n<=0x40000000u-(uintptr_t)p;
}
#include "dwc2_device.h"
static void usb_irq(void){
    if(hw.peripheral){
        // Mask until the foreground has consumed the endpoint status.
        usb_write(0x18,0);usb.event=1;return;
    }
    unsigned pending=usb_read(0x14)&usb_read(0x18);
    if(pending&(1u<<25)){
        uint32_t flags=usb_read(0x508);
        usb_write(0x508,flags);
        usb.event|=flags;
    }
    if(pending&(1u<<24)){
        unsigned port=usb_read(0x440);
        usb_write(0x440,port&~4u);
        if((port&2)||!(port&1))usb.event|=1u<<31;
    }
}
static void usb_start(void){
    if(!hw.usb||!hw.usb_irq||!hw.gic||!hw.cpu)return;
    if(pi_controller>=pi_count||usb_read(0x40)>>16!=0x4f54)return;
    if(hw.peripheral){dwc_device_start();return;}
    if(!(usb_read(0x14)&1))return;
    gic_enable(hw.usb_irq);
    pi_device[pi_controller].driver="DWC2";
    usb_write(8,0x21);
    usb_write(0x418,1);
    usb_write(0x50c,2);
    usb_write(0x18,3u<<24);
    usb_write(0x440,1<<12);
    if(usb_read(0x440)&1)usb_schedule(DEBOUNCE,100000);
}
static void usb_submit(unsigned in,unsigned pid,unsigned bytes){
    unsigned ep=usb.phase==INPUT?usb.iface.in>>1:0;
    unsigned size=ep?usb.iface.bytes:usb.packet;
    if(in&&bytes)bytes=size;
    uint32_t dma=usb_dma(packet,bytes);
    usb_write(0x508,0x3fff);
    usb_write(0x510,(pid<<29)|(1u<<19)|bytes);
    usb_write(0x514,dma);
    unsigned odd=(usb_read(0x408)^1)&1;
    usb_write(0x500,0x80000000|(odd<<29)|(usb.address<<22)|(1u<<20)|
        (ep?3u<<18:0)|(usb.speed==2?1u<<17:0)|(in<<15)|(ep<<11)|size);
}
static void control(unsigned phase,unsigned request,unsigned value,unsigned index,unsigned n){
    uint16_t setup[]={request,value,index,n};
    memcpy(packet,setup,8);
    usb.stage=0;usb.offset=0;usb.length=n;
    usb_schedule(phase,500000);
    usb_submit(0,3,8);
}
static void report(void){
    unsigned bytes=usb.iface.bytes,left=usb_read(0x510)&0x7ffff;
    if(left>bytes)return;
    bytes-=left;
    if(usb.iface.protocol==1&&bytes>=8)pi_keys(packet);
    if(usb.iface.protocol==2&&bytes>=3)
        pi_pointer((int8_t)packet[1],(int8_t)packet[2],packet[0]&7,bytes>3?(int8_t)packet[3]:0);
    usb.pid^=2;
}
static void dwc_step(void){
    if(!usb.event&&(!usb.due||pi_ticks()<usb.due))return;
    __asm__ volatile("msr daifset,#2":::"memory");
    unsigned event=usb.event;usb.event=0;
    __asm__ volatile("msr daifclr,#2; isb":::"memory");
    if(hw.peripheral){dwc_device_step();return;}
    // A previous channel halt can arrive during a new port debounce.
    if(!(event&(1u<<31))&&usb.due&&pi_ticks()<usb.due&&
       (usb.phase<=RECOVER||usb.phase==ADDRESSED||usb.phase==READY))return;
    unsigned state=usb.phase;
    usb.due=0;usb.phase=OFF;
    if(event&(1u<<31)){
        if(usb_read(0x500)&(1u<<31))usb_write(0x500,usb_read(0x500)|(1u<<30));
        if(pi_hid.role==2)pi_pointer(0,0,0,0);
        pi_keys((uint8_t[8]){0});
        pi_hid=(PiHid){0};pi_hid_changed();
        if(usb_read(0x440)&1)usb_schedule(DEBOUNCE,100000);
        return;
    }
    if(state==DEBOUNCE){
        usb_write(0x440,0x1100);
        usb_schedule(RESET,50000);return;
    }
    if(state==RESET){
        usb_write(0x440,0x1000);
        usb_schedule(RECOVER,20000);return;
    }
    if(state==RECOVER){
        unsigned port=usb_read(0x440);
        if(!(port&4))return;
        unsigned speed=(port>>17)&3;
        usb.speed=speed?speed:3;
        usb.packet=8;usb.address=0;
        control(FIRST,0x680,0x100,0,8);return;
    }
    if(state==ADDRESSED){control(DEVICE,0x680,0x100,0,18);return;}
    if(state==READY){
        usb_schedule(INPUT,500000);
        usb_submit(1,usb.pid,usb.iface.bytes);return;
    }
    if(!(event&2))return;
    for(unsigned k=0;k<(state==INPUT?usb.iface.bytes:usb.packet);k+=64)
        __asm__ volatile("dc ivac,%0"::"r"(packet+k):"memory");
    __asm__ volatile("dsb sy":::"memory");
    if(state==INPUT){
        if(event&1)report();
        else if(!(event&16))return;
        usb_schedule(READY,125u<<usb.iface.interval);return;
    }
    if(!(event&1)||!state)return;
    if(usb.stage<2){
        if(usb.stage==1){
            unsigned left=usb_read(0x510)&0x7ffff;
            if(left>=usb.packet||usb.packet-left>usb.length-usb.offset)return;
            memcpy(usb.data+usb.offset,packet,usb.packet-left);
            usb.offset+=usb.packet-left;
        }
        usb_schedule(state,500000);
        if(usb.offset<usb.length){
            usb.stage=1;usb_submit(1,(usb.offset/usb.packet)&1?0:2,usb.packet);
        }else{
            usb.stage=2;usb_submit(!usb.length,2,0);
        }
        return;
    }
    switch(state){
    case FIRST:
        usb.packet=usb.data[7];
        if(usb.packet==8||usb.packet==16||usb.packet==32||usb.packet==64)
            control(ADDRESS,0x500,1,0,0);
        break;
    case ADDRESS:usb.address=1;usb_schedule(ADDRESSED,3000);break;
    case DEVICE:
        pi_hid.vendor=usb.data[8]+256u*usb.data[9];
        pi_hid.product=usb.data[10]+256u*usb.data[11];
        control(CONFIG,0x680,0x200,0,9);break;
    case CONFIG:{
        unsigned n=usb.data[2]+256u*usb.data[3];
        if(n>=18&&n<=sizeof usb.data)control(SIZE,0x680,0x200,0,n);
        break;
    }
    case SIZE:{
        UsbConfig cfg;
        if(!usb_config(&cfg,usb.data,usb.length,usb.speed,0)||!cfg.count)return;
        for(unsigned i=0;i<cfg.count;i++){
            if(cfg.hid[i].protocol!=1&&cfg.hid[i].protocol!=2)continue;
            usb.iface=cfg.hid[i];
            control(SET_CONFIG,0x900,usb.data[5],0,0);
            break;
        }
        break;
    }
    case SET_CONFIG:control(PROTOCOL,0x0b21,0,usb.iface.number,0);break;
    case PROTOCOL:
        pi_hid.role=usb.iface.protocol;pi_hid.speed=usb.speed;
        pi_hid.interval=125u<<usb.iface.interval;pi_hid_changed();
        pi_log(usb.iface.protocol==1?"USB keyboard ready\n":"USB mouse ready\n");
        usb.pid=0;usb_schedule(READY,1);break;
    }
}
static inline int usb_pending(void){return usb.event||udc.returns.first;}
static inline void usb_step(void){
    dwc_step();
    usb_dispatch(&udc.returns);
}
