// Exercise the shared firmware/direct index without touching PCI ports.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <efi.h>
#include "drivers/pci/scan.h"

int main(void){
    // Force collisions across the end of the one-byte probe index.
    unsigned keys[MAX_DEVICES+1],n=0;
    for(unsigned rid=0;rid<65536&&n<=MAX_DEVICES;rid++){
        unsigned key=0x80000000u|(rid<<8);
        if(pci_slot(key)==pci_functions+255)keys[n++]=key;
    }
    assert(n==MAX_DEVICES+1);
    for(unsigned i=0;i<MAX_DEVICES;i++){
        assert(!pci_device(keys[i]));
        Device *d=pci_record(keys[i]);
        assert(d==devices+i&&d==pci_record(keys[i]));
        d->class_rev=i&1?0x0c033000:0x02000000;
    }
    pci_index();
    Device *next=pci_first(PCI_SERIAL_BUS);
    for(unsigned i=0;i<MAX_DEVICES;i++){
        assert(pci_device(keys[i])==devices+i&&pci_record(keys[i])==devices+i);
        if(i&1){assert(next==devices+i);next=pci_next(next);}
    }
    assert(!next&&device_count==MAX_DEVICES&&!hardware.pci_incomplete);
    assert(!pci_device(keys[MAX_DEVICES])&&!pci_record(keys[MAX_DEVICES]));
    assert(hardware.pci_incomplete&&pci_device(keys[0])==devices);
    puts("PASS PCI duplicate discovery, wrapped collisions, class order and full inventory");
}
