// One OTG controller, one role selected at boot. USB-A uses separate xHCI.
#include "drivers/usb/host/config.h"
Dwc2Hid dwc2_hid;
// Through READY the timer starts work. Later phases wait for a channel IRQ.
enum { OFF,DEBOUNCE,RESET,RECOVER,ADDRESSED,READY,
       FIRST,ADDRESS,DEVICE,CONFIG,SIZE,SET_CONFIG,PROTOCOL,INPUT };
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
static void dwc_update(unsigned reg,unsigned clear,unsigned set){
    usb_write(reg,(usb_read(reg)&~clear)|set);
}
// Only for registers where writing a one clears the corresponding flag.
static unsigned dwc_ack(unsigned reg){
    unsigned flags=usb_read(reg);
    usb_write(reg,flags);
    return flags;
}
static void usb_schedule(unsigned phase,uint64_t us){
    usb.phase=phase;usb.due=arm_ticks()+hz*us/1000000;
}
#include "dwc2_device.h"
static void usb_irq(void){
    if(hw.peripheral){
        // Mask until the foreground has consumed the endpoint status.
        usb_write(DWC_MASK,0);usb.event=1;return;
    }
    unsigned pending=usb_read(DWC_STATUS)&usb_read(DWC_MASK);
    if(pending&(1u<<25))usb.event|=dwc_ack(0x508);
    if(pending&(1u<<24)){
        unsigned port=usb_read(0x440);
        usb_write(0x440,port&~4u);
        if((port&2)||!(port&1))usb.event|=1u<<31;
    }
}
static void usb_start(void){
    if(!hw.usb||!hw.usb_irq||!hw.gic||!hw.cpu)return;
    if(dwc2_controller>=arm_count||usb_read(0x40)>>16!=0x4f54)return;
    if(udc.port.generation){
        if(udc.port.connected||!usb_device_unregister(&udc.port))return;
        usb.phase=OFF;usb.due=0;
    }
    if(hw.peripheral){dwc_device_start();return;}
    if(!(usb_read(DWC_STATUS)&1))return;
    if(!gic_route(hw.usb_irq,1))return;
    arm_device[dwc2_controller].driver="DWC2";
    usb_write(DWC_AHB,0x21);
    usb_write(0x418,1);
    usb_write(0x50c,2);
    usb_write(DWC_MASK,3u<<24);
    usb_write(0x440,1<<12);
    if(usb_read(0x440)&1)usb_schedule(DEBOUNCE,100000);
}
static void dwc_host_submit(unsigned phase,unsigned in,unsigned pid,unsigned bytes){
    usb_schedule(phase,500000);
    unsigned ep=phase==INPUT?usb.iface.in>>1:0;
    unsigned size=ep?usb.iface.bytes:usb.packet;
    uint32_t dma=dwc_dma(packet,bytes,in);
    usb_write(0x508,0x3fff);
    usb_write(0x510,(pid<<29)|(1u<<19)|bytes);
    usb_write(0x514,dma);
    unsigned odd=(usb_read(0x408)^1)&1;
    usb_write(0x500,0x80000000|(odd<<29)|(usb.address<<22)|(1u<<20)|
        (ep?3u<<18:0)|(usb.speed==2?1u<<17:0)|(in<<15)|(ep<<11)|size);
}
static void dwc_host_control(unsigned phase,unsigned request,unsigned value,unsigned index,unsigned n){
    uint16_t setup[]={request,value,index,n};
    memcpy(packet,setup,8);
    usb.stage=0;usb.offset=0;usb.length=n;
    dwc_host_submit(phase,0,3,8);
}
static void dwc_host_report(void){
    unsigned bytes=usb.iface.bytes,left=usb_read(0x510)&0x7ffff;
    if(left>bytes)return;
    bytes-=left;
    if(usb.iface.protocol==1&&bytes>=8)arm_keys(packet);
    if(usb.iface.protocol==2&&bytes>=3)
        arm_pointer((int8_t)packet[1],(int8_t)packet[2],packet[0]&7,bytes>3?(int8_t)packet[3]:0);
    usb.pid^=2;
}
static void dwc_host_step(unsigned event){
    // A previous channel halt can arrive during a new port debounce.
    unsigned state=usb.phase;
    if(!(event&(1u<<31))&&state<=READY&&arm_ticks()<usb.due)return;
    usb.due=0;usb.phase=OFF;
    if(event&(1u<<31)){
        unsigned channel=usb_read(0x500);
        if(channel&DWC_RUN)usb_write(0x500,channel|DWC_DISABLE);
        if(dwc2_hid.role==2)arm_pointer(0,0,0,0);
        arm_keys((uint8_t[8]){0});
        dwc2_hid=(Dwc2Hid){0};arm_hid_changed();
        if(usb_read(0x440)&1)usb_schedule(DEBOUNCE,100000);
        return;
    }
    switch(state){
    case OFF:return;
    case DEBOUNCE:usb_write(0x440,0x1100);usb_schedule(RESET,50000);return;
    case RESET:usb_write(0x440,0x1000);usb_schedule(RECOVER,20000);return;
    case RECOVER:{
        unsigned port=usb_read(0x440);
        if(!(port&4))return;
        unsigned speed=(port>>17)&3;
        usb.speed=speed?speed:3;
        usb.packet=8;usb.address=0;
        dwc_host_control(FIRST,0x680,0x100,0,8);return;
    }
    case ADDRESSED:dwc_host_control(DEVICE,0x680,0x100,0,18);return;
    case READY:dwc_host_submit(INPUT,1,usb.pid,usb.iface.bytes);return;
    }
    if(!(event&2))return;
    dwc_dma_complete(packet,state==INPUT?usb.iface.bytes:usb.packet);
    if(state==INPUT){
        if(event&1)dwc_host_report();
        else if(!(event&16))return;
        usb_schedule(READY,125u<<usb.iface.interval);return;
    }
    if(!(event&1))return;
    if(usb.stage<2){
        if(usb.stage==1){
            unsigned n=usb.packet-(usb_read(0x510)&0x7ffff);
            if(!n||n>usb.length-usb.offset)return;
            memcpy(usb.data+usb.offset,packet,n);usb.offset+=n;
        }
        if(usb.offset<usb.length){
            usb.stage=1;dwc_host_submit(state,1,(usb.offset/usb.packet)&1?0:2,usb.packet);
        }else{
            usb.stage=2;dwc_host_submit(state,!usb.length,2,0);
        }
        return;
    }
    switch(state){
    case FIRST:
        usb.packet=usb.data[7];
        if(usb.packet==8||usb.packet==16||usb.packet==32||usb.packet==64)
            dwc_host_control(ADDRESS,0x500,1,0,0);
        break;
    case ADDRESS:usb.address=1;usb_schedule(ADDRESSED,3000);break;
    case DEVICE:
        dwc2_hid.vendor=usb_word(usb.data+8);
        dwc2_hid.product=usb_word(usb.data+10);
        dwc_host_control(CONFIG,0x680,0x200,0,9);break;
    case CONFIG:{
        unsigned n=usb_word(usb.data+2);
        if(n>=18&&n<=sizeof usb.data)dwc_host_control(SIZE,0x680,0x200,0,n);
        break;
    }
    case SIZE:{
        UsbConfig cfg;
        if(!usb_parse_config(&cfg,usb.data,usb.length,usb.speed,0))return;
        for(unsigned i=0;i<cfg.count;i++){
            if(cfg.hid[i].protocol!=1&&cfg.hid[i].protocol!=2)continue;
            usb.iface=cfg.hid[i];
            dwc_host_control(SET_CONFIG,0x900,usb.data[5],0,0);
            break;
        }
        break;
    }
    case SET_CONFIG:dwc_host_control(PROTOCOL,0x0b21,0,usb.iface.number,0);break;
    case PROTOCOL:
        dwc2_hid.role=usb.iface.protocol;dwc2_hid.speed=usb.speed;
        dwc2_hid.interval=125u<<usb.iface.interval;arm_hid_changed();
        arm_log(usb.iface.protocol==1?"USB keyboard ready\n":"USB mouse ready\n");
        usb.pid=0;usb_schedule(READY,1);break;
    }
}
static inline int usb_pending(void){return usb.event||udc.returns.first;}
static inline void usb_step(void){
    if(usb.event||(usb.due&&arm_ticks()>=usb.due)){
        __asm__ volatile("msr daifset,#2":::"memory");
        unsigned event=usb.event;usb.event=0;
        __asm__ volatile("msr daifclr,#2; isb":::"memory");
        if(hw.peripheral)dwc_device_step(event);
        else dwc_host_step(event);
    }
    if(udc.returns.first)usb_dispatch(&udc.returns);
}
