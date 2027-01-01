#include "../../../core/interrupts/pci_modes.h"
static void device_prop(Bounds b,int row,const char *key,const char *value,unsigned color){
    int y=b.y+47+row*clamp_value((b.h-34)/6,40,51);
    label(b.x,y,b.x+b.w,15,DESK_DIM,key);
    label(b.x,y+20,b.x+b.w,17,color,value);
}
static void hw_capacity(char *out,uint64_t size){
    if(size)capacity(out,size,size<(1ULL<<30));
    else append_text(out,"Unknown");
}
static void processor_name(char *out){
    const char *s=hardware.processor;
    char *p=out;
    while(*s){
        if(begins(s," CPU @")||begins(s," @ "))break;
        if(begins(s,"(R)"))s+=3;
        else if(begins(s,"(TM)"))s+=4;
        else if(*s==' '&&(p==out||s[1]==' '))s++;
        else *p++=*s++;
    }
    if(p==out)append_text(out,"Unknown");else *p=0;
}
static void device_properties(Bounds b,uint64_t key){
    char v[96],*p;
    device_label(key,v,sizeof v);
    label(b.x,b.y+20,b.x+b.w,19,FG,v);
    if(key==HW_ROOT){
        device_prop(b,0,"Manufacturer",*manufacturer?manufacturer:"Unknown",FG);
        processor_name(v);device_prop(b,1,"Processor",v,FG);
        hw_capacity(v,hardware.incomplete?0:hardware.installed);
        device_prop(b,2,"Installed memory",v,FG);
        p=number(v,hw_pci_count());
        if(hardware.pci_incomplete)p=append_text(p,"+");
        number(append_text(p," / "),manager.usb);
        device_prop(b,3,HW_BUS " devices / USB devices",v,hardware.pci_incomplete?WARM:FG);
        device_prop(b,4,"DMA mapping",hardware.mapping?hardware.mapping:"Unknown",FG);
        device_prop(b,5,"Native",NATIVE_MODE(""),GREEN);
    }else if(key==HW_MONITORS){
        number(v,displays.count);device_prop(b,0,"Connected displays",v,FG);
        device_prop(b,1,"Layout","Settings / Display",DESK_DIM);
    }else if(key>=HW_MONITOR_KEY){
        const UiMonitor *m=device_monitor(key);
        if(!m){device_prop(b,0,"Status","Disconnected",DESK_DIM);return;}
        device_prop(b,0,"Status",display_role(m),m->active?GREEN:DESK_DIM);
        display_mode(v,m);device_prop(b,1,"Resolution and aspect ratio",v,FG);
        if(display_independent(m)){
            p=signed_number(v,m->x);
            signed_number(append_text(p,", "),m->y);
            device_prop(b,2,"Position from main display",v,FG);
        }
    }else if(key==HW_CPU||(key<HW_DIMM&&key>=HW_CORE)){
        processor_name(v);
#ifdef NATIVE_ARM64
        if(key!=HW_CPU)append_text(v,arm_cpu_model(hw_topology()->location[key-HW_CORE].core));
#endif
        device_prop(b,0,"Processor",v,FG);
        if(key==HW_CPU){
            const CpuTopology *t=hw_topology();
            number(append_text(number(v,t->cores)," / "),t->count);
            device_prop(b,1,"Cores / logical CPUs",v,FG);
#ifdef NATIVE_ARM64
            append_text(number(v,arm_cpu[0].boot_mhz)," MHz");
            device_prop(b,2,"Core 0 boot clock",arm_cpu[0].boot_mhz?v:"Unavailable",FG);
#else
            append_text(number(v,panel.mhz)," MHz");device_prop(b,2,"Core 0 active clock",panel.mhz?v:"Idle",FG);
#endif
            append_text(number(v,panel.temperature)," \260C");device_prop(b,3,"Temperature",panel.temperature?v:"Unknown",FG);
        }else{
            unsigned i=key-HW_CORE;
            const CpuLocation *loc=hw_topology()->location+i;
            char *p=append_text(number(v,loc->package)," / ");
            number(append_text(number(p,loc->core)," / "),loc->thread);
            device_prop(b,1,"Socket / core / thread",v,FG);
            number(v,loc->hardware_id);device_prop(b,4,HW_ID,v,FG);
#ifdef NATIVE_ARM64
            unsigned mhz=arm_cpu[loc->core].boot_mhz;
            append_text(number(v,mhz)," MHz");device_prop(b,5,"Boot clock",mhz?v:"Unavailable",FG);
#endif
            int online=!i||panel.job[i]!=4;
            device_prop(b,2,"Status",!online?"Unavailable":i&&panel.job[i]?"Running job":"Online",online?GREEN:WARM);
            append_text(number(v,hw_load(i)),"%");device_prop(b,3,"Load",online?v:"--",FG);
        }
    }else if(key==HW_RAM){
        hw_capacity(v,hardware.incomplete?0:hardware.installed);
        device_prop(b,0,"Installed memory",v,FG);
        number(v,hardware.count);device_prop(b,1,"Reported modules",v,FG);
        hw_capacity(v,panel.ram_free*4096);device_prop(b,2,"Free in Native pool",v,FG);
        device_prop(b,3,"Source","Firmware memory table",FG);
    }else if(key<=HW_SYSTEM){
        number(v,manager.counts[key]);device_prop(b,0,"Devices in group",v,FG);
        device_prop(b,1,"Navigation","Select a device for details.",DESK_DIM);
        if(key==HW_DISPLAY){
            p=number(v,screen.width);number(append_text(p," x "),screen.height);
            device_prop(b,2,"Framebuffer",v,FG);
            device_prop(b,3,"Renderer","CPU",FG);
        }
    }else if(key<HW_PCI){
        MemoryModule *m=hardware.modules+key-HW_DIMM;
        hw_capacity(v,m->bytes);device_prop(b,0,"Capacity",v,FG);
        append_text(number(v,m->speed)," MT/s");device_prop(b,1,"Configured speed",m->speed?v:"Unknown",FG);
        device_prop(b,2,"Source","Firmware memory table",FG);
    }else if(key<HW_PORT){
        PciInfo d=hw_pci(key-HW_PCI);
        int active=d.status==DEVICE_LINK||d.status==DEVICE_READY||d.status==DEVICE_RUNNING;
        device_prop(b,0,"Status",device_pci_status(d.status),active?GREEN:d.status?WARM:FG);
        if(d.generation&&d.driver){
            number(append_text(copy_text(v,64,d.driver),"   #"),d.generation);
            device_prop(b,1,"Driver",v,FG);
        }else device_prop(b,1,"Driver",d.driver?d.driver:"No Native driver",d.driver?FG:DESK_DIM);
#ifdef NATIVE_ARM64
        hw_address(v,d.address);device_prop(b,2,d.id?"PCI address":"Register base",v,FG);
        if(d.id){hw_pair(v,d.id,d.id>>16);device_prop(b,3,"Vendor / Device",v,FG);}
        else device_prop(b,3,"Source","Firmware device tree",FG);
        if(d.irq){number(v,d.irq);device_prop(b,4,"GIC interrupt",v,FG);}
        if(d.reason)device_prop(b,5,"Reason",d.reason,WARM);
        else if(d.dma_bits){number(v,d.dma_bits);device_prop(b,5,"DMA address bits",v,FG);}
#else
        hw_pair(v,d.id,d.id>>16);device_prop(b,2,"Vendor / Device",v,FG);
        hw_address(v,d.address);device_prop(b,3,"PCI address",v,FG);
        p=hw_hex(v,d.cls,6);hw_hex(append_text(p,"   /   "),d.revision,2);
        device_prop(b,4,"Class / Revision",v,FG);
        const char *cap=d.msix?(d.msi?"MSI-X, MSI":"MSI-X"):d.msi?"MSI":"None reported";
        const char *mode=irq_name(d.irq);
        if(d.reason&&*d.reason)
            device_prop(b,5,active?"Driver result":"Reason",d.reason,active?FG:WARM);
        else if(d.generation&&!active)device_prop(b,5,"IRQ capabilities",cap,FG);
        else if(d.dma_bits){
            number(append_text(append_text(v,mode)," / "),d.dma_bits);
            device_prop(b,5,"Interrupt / DMA bits",v,FG);
        }else device_prop(b,5,d.driver?"Interrupt mode":"IRQ capabilities",d.driver?mode:cap,FG);
#endif
    }else{
        UsbInfo u=port_info(key);
        if(!u.port){device_prop(b,0,"Status","Disconnected",DESK_DIM);return;}
        device_prop(b,0,"Status",device_usb_status(u),u.ready&&!u.ejected?GREEN:WARM);
        device_prop(b,1,"Driver",device_usb_driver(u),FG);
        hw_pair(v,u.vid,u.pid);device_prop(b,2,"Vendor / Product",u.vid?v:"Unknown",FG);
        static const char speed[][16]={"Unknown","Full speed","Low speed","High speed","SuperSpeed","SuperSpeedPlus"};
        device_prop(b,3,"Bus speed",speed[u.speed<=5?u.speed:0],FG);
        if(u.cls==8){
            hw_capacity(v,u.capacity);device_prop(b,4,"Capacity",v,FG);
            if(u.mount){
                p=append_text(v,"/usb");if(u.mount>1)p=number(p,u.mount);
                p=append_text(append_text(p,"   "),u.format);append_text(p,u.writable?"   RW":"   RO");
            }else append_text(v,"Not mounted");
            device_prop(b,5,"Mount",v,FG);
        }else if(u.cls==9){
            number(v,u.ports);device_prop(b,4,"Downstream ports",v,FG);
        }else if(u.interval_us&&u.ready){
            append_text(number(v,u.interval_us)," us");
            device_prop(b,4,"USB interval",v,FG);
            number(v,u.report_rate);
            device_prop(b,5,"Mouse reports / s",v,FG);
        }else if(u.diag){
            number(v,u.diag);device_prop(b,4,"Controller code",v,WARM);
        }
    }
}
