#pragma once
// Gen9 GTTMMADR. The lower half is MMIO and the upper half holds GGTT
// entries. Only inspect the non-aperture region. An invalid PTE is one
// prerequisite for a mapping, never by itself a grant of ownership.
static void skl_media_info(Report *r){
    Device *d=gpu.device;
    if(!d||gpu.kind!=GPU_INTEL||!skylake_programmable(d->id)||!gpu.regs){
        SAY("No HD 530");return;
    }
    unsigned ggc=pci_read(d->key,0x50)&65535,ggms=(ggc>>6)&3;
    uint64_t size=ggms?1ull<<(20+ggms):0;
    SAY("Gen9 | GGC ");HEX(ggc,4);SAY(" | PCI ");HEX(pci_read(d->key,4)&65535,4);
    SAY(" | BAR ");DEC(d->length[0]);SAY(" | aperture ");DEC(gpu.capacity);
    SAY(" | GGTT bytes ");DEC(size);ENDL();
    SAY("IRQ ");HEX(skl_de_read(gpu.regs,0x44200),8);
    SAY(" | GT1 ");HEX(skl_de_read(gpu.regs,0x4431c),8);
    SAY(" | media wake ");HEX(skl_de_read(gpu.regs,0xd88),8);
    SAY(" | DMA ");SAY(dma_guard.mode?dma_guard.mode:"direct");
    if(!size||d->length[0]!=16u<<20||!gpu.capacity||gpu.capacity>=size*512)return;
    volatile uint64_t *pte=(volatile uint64_t *)(gpu.regs+(8u<<20));
    unsigned index=gpu.capacity>>12;
    if(!display_mapping((uintptr_t)pte+index*8,4096,1))return;
    unsigned absent=0,uniform=0;
    uint64_t first=pte[index];
    for(unsigned i=0;i<512;i++){
        uint64_t entry=pte[index+i];
        absent+=!(entry&1);
        uniform+=entry==first;
    }
    SAY(" | high PTEs absent ");DEC(absent);SAY(" same ");DEC(uniform);
}
