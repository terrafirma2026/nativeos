#pragma once
// Physical destination for PCI messages and I/O APIC pins. Only the BSP
// installs routes. 255 is broadcast and must never be used as a destination.
static unsigned irq_target(unsigned core){
#ifdef __i386__
    return core||!local_apic?255:local_apic[8]>>24;
#else
    unsigned bsp=cpu_leaf(1,0).b>>24;
    if(!core)return bsp;
    if(!worker_online(core))return 255;
    volatile UINT32 *p=speed_pages[core-1];
    if(!p||!worker_identified(p))return 255;
    unsigned id=p[AP_ID/4];
    return id==bsp?255:id;
#endif
}
