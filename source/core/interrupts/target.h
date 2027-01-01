#pragma once
// Physical destination for PCI messages and I/O APIC pins. Only the BSP
// installs routes. 255 is broadcast and must never be used as a destination.
static unsigned irq_target(unsigned core){
#ifdef __i386__
    return core||!local_apic?255:cpu_topology.location[0].hardware_id;
#else
    if(core>=cpu_topology.count)return 255;
    unsigned bsp=cpu_topology.location[0].hardware_id;
    if(!core)return bsp;
    if(!worker_online(core))return 255;
    volatile UINT32 *p=speed_pages[core-1];
    if(!p||!worker_identified(p))return 255;
    unsigned id=p[AP_ID/4];
    return id<255&&id!=bsp&&id==cpu_topology.location[core].hardware_id?id:255;
#endif
}
