// Register the host in Live too. Only a selected workspace may start it.
CardHost card;
static void card_register(CardHost host){
    if(!host.base||!host.irq||arm_count>=ARM_DEVICES)return;
    host.slot=arm_count;
    device(host.kind==CARD_EMMC?"eMMC":"microSD",host.base,0x080500,host.irq,NULL);
    card=host;
}
static inline int card_irq(unsigned id){
    if(!card.base||card.irq!=id)return 0;
    sdhci_irq(card.base);
    return 1;
}
int card_route(void){return card.base&&gic_route(card.irq,1);}
