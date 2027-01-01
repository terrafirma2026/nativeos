#pragma once
enum { IRQ_NONE, IRQ_MSI, IRQ_MSIX, IRQ_INTX };
static inline const char *irq_name(unsigned mode){
    return mode==IRQ_INTX?"INTx":mode==IRQ_MSIX?"MSI-X":mode==IRQ_MSI?"MSI":"Inactive";
}
