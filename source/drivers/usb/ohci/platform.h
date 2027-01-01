#pragma once
// Platform discovery supplies a ready bus and a dedicated interrupt.
enum { OHCI_BUSES=2 };
typedef struct {uintptr_t base;unsigned slot,irq;} OhciBus;
extern OhciBus ohci_bus[OHCI_BUSES];
extern unsigned ohci_count;
int ohci_irq(unsigned);
int ohci_route(unsigned,int);
