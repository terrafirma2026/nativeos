#pragma once
typedef struct {
    UINT32 key,id,class_rev,bar[6];
    UINT8 msi,msix,assigned,next_class;
    UINT64 length[6];
} Device;
// Relative links preserve firmware order and work for a single board endpoint.
static inline Device *pci_next(Device *d){
    return d->next_class?d+d->next_class:0;
}
