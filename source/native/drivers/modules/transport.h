// One control page per registered USB driver or bound PCI function.
#ifndef NATIVE_MODULE_TRANSPORT_H
#define NATIVE_MODULE_TRANSPORT_H
#include "../usb/class.h"
typedef struct {
    ModuleImage image;
    Device *device; // NULL for an exact USB VID/PID registration
    UsbClass usb;
    unsigned index,command,install;
#ifndef NATIVE_USB_MODULES
    unsigned irq,channel,draining;
#endif
} Module;
_Static_assert(sizeof(Module)<=4096,"driver control page");
_Static_assert(MAX_DEVICES<=UINT8_MAX,"PCI owner index");
static struct {
    Module *slot[MAX_DEVICES];
    uint8_t owner[MAX_DEVICES];
    unsigned count,generation,locked;
} modules;
#ifndef NATIVE_USB_MODULES
#include "pci.h"
#endif
#endif
