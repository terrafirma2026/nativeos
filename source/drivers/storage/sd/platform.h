#pragma once
#include "../arm.h"
typedef struct {
    uintptr_t base;
    unsigned irq,slot,kind;
    unsigned (*prepare)(uintptr_t base);
} CardHost;
extern CardHost card;
int card_route(void);
void card_interrupt(void);
