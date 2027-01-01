#include "inventory.h"
static unsigned cooling_count,fan_nominal,probe_count;
#include "mmio.h"
static inline UINT16 io16(UINT16 port){
    UINT16 x;
    __asm__ volatile("inw %w1,%w0":"=a"(x):"d"(port):"memory");
    return x;
}
