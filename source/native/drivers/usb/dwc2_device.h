// DWC2 device role. Share the host's IRQ, deadline and cache-aligned buffer.
// Only the foreground writes controller state. EP0 OUT and IN own distinct lines.
#include "device.h"
enum {
    DWC_ROLE=INPUT+1,DWC_RESET,DWC_READY,
    DWC_AHB=0x008,DWC_USB=0x00c,DWC_RST=0x010,DWC_STATUS=0x014,DWC_MASK=0x018,
    DWC_CFG=0x800,DWC_CTL=0x804,DWC_IN=0x900,DWC_OUT=0xb00,
    DWC_ACTIVE=1<<15,DWC_STALL=1<<21,DWC_CNAK=1<<26,DWC_DISCONNECT=2,
    DWC_BUS_RESET=1<<12,DWC_ENUM=1<<13,DWC_IN_IRQ=1<<18,DWC_OUT_IRQ=1<<19,
    DWC_EVENTS=DWC_BUS_RESET|DWC_ENUM|DWC_IN_IRQ|DWC_OUT_IRQ
};
static UsbDeviceControl control_device;
static void dwc_device_start(void){
    unsigned caps=usb_read(0x48);
    // Require a device-capable core with internal buffer DMA.
    if((caps&7)>4||((caps>>3)&3)!=2)return;
    usb_write(DWC_MASK,0);
    usb_write(DWC_AHB,0);
    if(!(usb_read(DWC_STATUS)&1))usb_write(DWC_CTL,DWC_DISCONNECT);
    usb_write(DWC_USB,(usb_read(DWC_USB)&~(1u<<29))|(1u<<30));
    usb_schedule(DWC_ROLE,100000); // allow the mode change to settle
}
static void dwc_receive_setup(void){
    usb_write(DWC_OUT+0x14,usb_dma(packet,64));
    usb_write(DWC_OUT+0x10,(1u<<29)|(1u<<19)|8);
    usb_write(DWC_OUT,(1u<<31)|DWC_ACTIVE|DWC_CNAK);
}
static void dwc_bus_reset(void){
    control_device=(UsbDeviceControl){.vendor=hw.usb_vid,.product=hw.usb_pid};
    usb_write(DWC_CFG,1u<<18); // high speed, address zero, buffer DMA
    usb_write(DWC_IN+8,~0u);usb_write(DWC_OUT+8,~0u);
    usb_write(0x810,1|8); // IN complete or timeout
    usb_write(0x814,1|8); // OUT complete or SETUP
    usb_write(0x81c,0x10001); // endpoint zero in both directions
    usb_write(DWC_IN,DWC_ACTIVE);
    dwc_receive_setup();
}
static void dwc_setup(void){
    usb_dma(packet,64);
    int n=usb_device_setup(&control_device,packet,packet+64);
    if(n<0){
        usb_write(DWC_IN,DWC_ACTIVE|DWC_STALL);
        dwc_receive_setup();
        return;
    }
    // DWC2 latches the new address at the SET_ADDRESS status handshake.
    if(usb_word(packet)==0x500)
        usb_write(DWC_CFG,(usb_read(DWC_CFG)&~(127u<<4))|(control_device.address<<4));
    if(n){ // Arm the zero-length OUT status stage before starting the IN data.
        usb_write(DWC_OUT+0x14,usb_dma(packet,64));
        usb_write(DWC_OUT+0x10,(1u<<29)|(1u<<19)|64);
        usb_write(DWC_OUT,(1u<<31)|DWC_ACTIVE|DWC_CNAK);
    }else dwc_receive_setup();
    usb_write(DWC_IN+0x14,usb_dma(packet+64,n));
    usb_write(DWC_IN+0x10,(1u<<19)|n);
    usb_write(DWC_IN,(1u<<31)|DWC_ACTIVE|DWC_CNAK);
}
static void dwc_device_step(void){
    unsigned phase=usb.phase;
    usb.due=0;
    if(phase!=DWC_READY){
        usb.phase=OFF;
        unsigned reset=usb_read(DWC_RST);
        if((usb_read(DWC_STATUS)&1)||!(reset&(1u<<31))||(reset&1)){
            pi_log("DWC2 peripheral unavailable\n");return;
        }
        if(phase==DWC_ROLE){
            usb_write(DWC_RST,1);
            usb_schedule(DWC_RESET,10000);
            return;
        }
        if(phase!=DWC_RESET)return;
        usb_write(DWC_CTL,DWC_DISCONNECT);
        usb_write(DWC_AHB,1u<<5);
        usb_write(DWC_STATUS,~0u);
        usb.phase=DWC_READY;
        pi_device[pi_controller].driver="DWC2 device";
        pi_log("DWC2 device ready\n");
        // A controller alone has no USB identity. Leave the pull-up disabled.
        if(!hw.usb_vid)return;
        dwc_bus_reset();
        gic_enable(hw.usb_irq);
        usb_write(DWC_MASK,DWC_EVENTS);
        usb_write(DWC_AHB,(1u<<5)|1);
        usb_write(DWC_CTL,(1u<<10)|(1u<<8)); // release global NAKs and connect
        return;
    }
    unsigned status=usb_read(DWC_STATUS)&DWC_EVENTS;
    usb_write(DWC_STATUS,status&(DWC_BUS_RESET|DWC_ENUM));
    if(status&DWC_BUS_RESET)dwc_bus_reset();
    else{
        if(status&DWC_IN_IRQ){
            unsigned flags=usb_read(DWC_IN+8);
            usb_write(DWC_IN+8,flags);
            if(flags&8)dwc_receive_setup();
        }
        if(status&DWC_OUT_IRQ){
            unsigned flags=usb_read(DWC_OUT+8);
            usb_write(DWC_OUT+8,flags);
            if(flags&8)dwc_setup();
            else if(flags&1)dwc_receive_setup();
        }
    }
    usb_write(DWC_MASK,DWC_EVENTS);
}
