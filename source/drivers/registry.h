// Inventory of built-in PCI drivers. No device access or activation here.
// Discovery runs once after PCI enumeration. The selected binding belongs
// to a generation, independent of list order in the Device Manager.
#ifndef NATIVE_PCI_REGISTRY_H
#define NATIVE_PCI_REGISTRY_H
#include <stdint.h>
typedef struct { uint32_t id,class_rev; } NdPciId;
typedef struct { uint32_t id,class_rev,mask; } NdPciRule;
typedef struct {
    const NdPciRule *rules;
    unsigned rule_count;
    const char *name;
    Device *selected;     // This adapter supports one controller.
} NdAdapter;
static struct {
    uint32_t generation;
    uint8_t candidate[MAX_DEVICES];
} nd_pci;
enum { ND_NONE=0, ND_AMBIGUOUS=255 };

// An exact revision has priority. Never pick arbitrarily between equal
// candidates. Only the registry may claim a device, never a paint query.
static unsigned nd_choose(const NdAdapter *list,unsigned count,NdPciId id){
    unsigned best=ND_NONE,priority=0;
    for(unsigned j=0;j<count;j++){
        const NdAdapter *a=list+j;
        unsigned match=0;
        for(unsigned k=0;k<a->rule_count;k++){
            const NdPciRule *r=a->rules+k;
            if(id.id!=r->id||((id.class_rev^r->class_rev)&r->mask))continue;
            if((r->mask&255)==255){match=2;break;}
            match=1;
        }
        if(!match||match<priority)continue;
        best=match==priority?ND_AMBIGUOUS:j+1;
        priority=match;
    }
    return best;
}
static void nd_enumerate(NdAdapter *list,unsigned count,uint8_t group){
    for(unsigned j=0;j<count;j++)list[j].selected=NULL;
    if(nd_pci.generation==UINT32_MAX)return; // Retire before wrap.
    nd_pci.generation++;
    __builtin_memset(nd_pci.candidate,0,sizeof nd_pci.candidate);
    for(Device *d=pci_first(group);d;d=pci_next(d)){
        unsigned id=nd_choose(list,count,(NdPciId){d->id,d->class_rev});
        nd_pci.candidate[d-devices]=(uint8_t)id;
        if(id!=ND_NONE&&id!=ND_AMBIGUOUS&&!list[id-1].selected)list[id-1].selected=d;
    }
}
#endif
