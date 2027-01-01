// The root port is separate from the xHCI 20-bit route. Each downstream
// hop occupies four bits, starting at the low end nearest the root.
#ifndef NATIVE_USB_ROUTE_H
#define NATIVE_USB_ROUTE_H
#include <stdint.h>
enum { USB_HOPS=5, USB_HUB_PORTS=15 };
// The controller slot scopes the root port. A missing hop cannot be a
// downstream address, even if removing it would give a valid parent path.
static inline uint64_t usb_path_key(unsigned controller,unsigned port,unsigned route){
    if(!port||port>255||route>0xfffff)return 0;
    for(unsigned r=route;r;r>>=4)if(!(r&15))return 0;
    return ((uint64_t)controller<<28)|(port<<20)|route;
}
static inline unsigned usb_depth(unsigned route){
    return route?(32u-__builtin_clz(route)+3)/4:0;
}
static inline unsigned usb_child(unsigned parent,unsigned port){
    unsigned depth=usb_depth(parent);
    if(!port||port>USB_HUB_PORTS||depth>=USB_HOPS)return 0;
    return parent|(port<<(4*depth));
}
static inline unsigned usb_parent(unsigned route){
    return route?route&((1u<<(4*(usb_depth(route)-1)))-1):0;
}
static inline int usb_branch(unsigned parent,unsigned route){
    unsigned bits=4*usb_depth(parent);
    return bits==32?route==parent:(route&((1u<<bits)-1))==parent;
}
// A full-speed hub below a high-speed hub inherits its upstream translator.
// High-speed hubs run on alternate setting zero (one shared TT).
static inline unsigned usb_translator(unsigned inherited,unsigned slot,unsigned parent_speed,
                                      unsigned port,unsigned speed){
    if(speed>2)return 0;
    return parent_speed==3?slot|(port<<8):inherited;
}
#endif
