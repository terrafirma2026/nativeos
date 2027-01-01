// The monitor, desktop and console observe this binding. A match does
// not map a BAR, issue a codec verb, allocate DMA or enable a stream.
#include "drivers/registry.h"
static const NdPciRule hda_rules[]={
    {0xa2f08086,0x04030000,0xffffff00},
    {0x26688086,0x04030000,0xffffff00},
    {0x293e8086,0x04030000,0xffffff00}
};
enum { ND_HDA };
static NdAdapter pci_adapters[]={
    [ND_HDA]={hda_rules,sizeof hda_rules/sizeof *hda_rules,"Intel HD Audio",NULL}
};
enum { ND_COUNT=sizeof pci_adapters/sizeof *pci_adapters };
_Static_assert((unsigned)ND_COUNT<ND_AMBIGUOUS,"driver index width");
static struct {unsigned starting,draining,stopped;const char *error;} ha_state;
static void audio_probe(void){
    if(hd.dev||hd.started||ha_state.starting||audio_closing)return;
    nd_enumerate(pci_adapters,ND_COUNT,PCI_MEDIA);
    hd.dev=pci_adapters[ND_HDA].selected;
    if(hd.dev)sound.status="HD Audio detected";
}
