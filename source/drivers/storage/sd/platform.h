#pragma once
enum {CARD_SD=1,CARD_EMMC=4};
typedef struct {
    uintptr_t base;
    unsigned irq,slot,kind;
    unsigned (*prepare)(uintptr_t base);
} CardHost;
extern CardHost card;
int card_route(void);
void sdhci_irq(uintptr_t base);
