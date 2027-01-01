#pragma once
#include "drivers/pci/direct.h"
static int nvme_idle(uintptr_t base){
    unsigned version=read32(base+8);
    return (version>>16)&&version!=~0u&&!(read32(base+0x14)&1)&&!(read32(base+0x1c)&3);
}
static const PciMatch nvme_pci={0x010802,0,0,8192,nvme_idle};
