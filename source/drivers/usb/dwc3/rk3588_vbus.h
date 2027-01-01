// RK3588 USB2PHY0 GRF. BVALID is filtered by the PHY, independent
// of the DWC3 event ring. Firmware keeps the data role and VBUS supply.
#pragma once
enum { VBUS_RISE=2, VBUS_FALL=4, VBUS_EDGES=6, VBUS_IRQ=425 };
static struct {
    uintptr_t grf;
    unsigned events;
    uint8_t available,routed;
} vbus;
static inline int d3_session(void){
    return vbus.grf&&(read32(vbus.grf+0xc0)&64);
}
static inline int d3_vbus_pending(void){
    return __atomic_load_n(&vbus.events,__ATOMIC_RELAXED)!=0;
}
static inline unsigned d3_vbus_take(void){
    return __atomic_exchange_n(&vbus.events,0,__ATOMIC_RELAXED);
}
static inline int d3_vbus_irq(unsigned id){
    if(id!=VBUS_IRQ||!vbus.routed)return 0;
    unsigned bits=read32(vbus.grf+0x84)&VBUS_EDGES;
    if(bits){
        write32(vbus.grf+0x88,bits);
        __atomic_fetch_or(&vbus.events,bits,__ATOMIC_RELAXED);
    }
    return 1;
}
static inline void d3_unwatch(void){
    if(!vbus.routed)return;
    write32(vbus.grf+0x80,VBUS_EDGES<<16);
    gic_route(VBUS_IRQ,0);
    vbus.routed=0;
    d3_vbus_take();
}
static inline int d3_watch(void){
    uintptr_t b=vbus.grf;
    if(!vbus.available||!b||vbus.routed||read32(b+0x80)||(read32(b+0x10)&8)||!gic_route(VBUS_IRQ,1))return 0;
    vbus.routed=1;
    write32(b+0x88,VBUS_EDGES);
    write32(b+0x80,(VBUS_EDGES<<16)|VBUS_EDGES);
    if(read32(b+0x80)==VBUS_EDGES)return 1;
    d3_unwatch();
    return 0;
}
