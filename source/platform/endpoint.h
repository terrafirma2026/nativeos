#ifndef NATIVE_ENDPOINT_H
#define NATIVE_ENDPOINT_H
// Validate the boot assignment at binding and DMA ownership changes only.
// A lost assignment cannot be reused by a replacement at the same BDF.
static int pci_endpoint(Device *d){
    if(!d||!d->assigned)return 0;
    if(pci_read(d->key,0)==d->id&&pci_read(d->key,8)==d->class_rev){
        unsigned i=0;
        while(i<6&&pci_read(d->key,16+i*4)==d->bar[i])i++;
        if(i==6)return 1;
    }
    d->assigned=0;
    return 0;
}
#endif
