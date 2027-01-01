#pragma once
#include <stdint.h>
// Segment zero. Record only unambiguous, forward links. The register
// already read to discover the secondary bus also identifies its owner.
static inline unsigned pci_secondary(uint8_t *owners,unsigned bus,unsigned range,unsigned slot){
    unsigned child=(range>>8)&255;
    if((range&255)==bus&&child>bus&&child<=((range>>16)&255))
        owners[child]=owners[child]?255:slot+1;
    return child;
}
static inline unsigned pci_upstream(const uint8_t *owners,unsigned key){
    unsigned owner=owners[(key>>16)&255];
    return owner==255?0:owner;
}
