#pragma once
// Paired EHCI/OHCI controllers share a PHY but own separate IRQs and queues.
enum { USB2_BUSES=2 };
typedef struct {uintptr_t base;unsigned slot,irq;} Usb2Bus;
extern Usb2Bus ehci_bus[USB2_BUSES],ohci_bus[USB2_BUSES];
extern unsigned ehci_count,ohci_count;
int ehci_irq(unsigned);
int ohci_irq(unsigned);
int usb2_route(unsigned,int);
