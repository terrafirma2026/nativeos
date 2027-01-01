// Read controller-owned state on core 0. No MMIO, descriptor requests,
// PCI rescans or filesystem calls that perform I/O in the paint path.
_Static_assert((int)MAX_DEVICES<=HW_PCI_LIMIT,"Device Manager capacity");
static unsigned hw_pci_count(void){return device_count;}
#ifdef NATIVE_X64_HOST
static int module_inventory(unsigned index,PciInfo *p);
#endif
static PciInfo hw_pci(unsigned i){
    const Device *d=devices+i;
    DriverBinding binding=driver_builtin(d);
    PciInfo p={.id=d->id,.address=d->key,.cls=d->class_rev>>8,.revision=d->class_rev&255,
               .msi=d->msi,.msix=d->msix,.driver=binding.name};
    if(binding.kind==DRIVER_GPU){
        p.status=outputs.count?DEVICE_RUNNING:DEVICE_NO_LINK;
    }else if(binding.kind==DRIVER_NET){
        p.irq=msi_live;p.status=panel.mbps?DEVICE_LINK:DEVICE_NO_LINK;
    }else if(binding.kind==DRIVER_DISK){
        p.irq=nv_irq_mode;p.status=nv.stage==20?DEVICE_READY:DEVICE_FAILED;
    }else if(binding.kind==DRIVER_USB){
        XHost *hc=binding.usb;
        p.irq=hc->mode;p.ports=hc->ports;
        p.status=hc->state==X_RUNNING?DEVICE_RUNNING:DEVICE_STOPPED;
        p.reason=xirq_error(hc->state);
    }else if(binding.kind==DRIVER_WIFI){
        p.irq=wifi.irq;p.status=sta.phase==STA_UP?DEVICE_RUNNING:DEVICE_NO_LINK;
    }else if(binding.kind==DRIVER_HDA){
        unsigned match=nd_pci.candidate[i];
        if(!match||match==ND_AMBIGUOUS){
            p.status=DEVICE_UNBOUND;
            p.reason=match?"Multiple drivers match":"Unsupported controller";
        }else{
            const NdAdapter *a=&pci_adapters[match-1];
            p.driver=a->name;
            if(a->selected!=d){
                p.status=DEVICE_UNBOUND;p.reason="Another controller selected";
            }else{
                p.generation=nd_pci.generation;p.irq=hd.irq;
                if(ha_state.starting)p.status=DEVICE_STARTING;
                else if(ha_state.draining)p.status=DEVICE_DRAINING;
                else if(hd.fault||ha_state.error){
                    p.status=DEVICE_FAILED;
                    p.reason=ha_state.error?ha_state.error:"Controller fault";
                }else if(ha_state.stopped)p.status=DEVICE_STOPPED;
                else{
                    p.status=hd.started?DEVICE_READY:DEVICE_DETECTED;
#ifdef NATIVE_X64_HOST
                    // Offer the package without touching registers. A PCI
                    // candidate is provisional until Sound probes the codec.
                    if(d->id==0xa2f08086&&(!hd.started||(hd.codec&&
                       ha_profile_target(d->id,d->class_rev,hd.codec->id,hd.codec->combo))))
                        p.store_row=STORE_FILTER+1;
#endif
                    if(ha_filter_bound())p.driver="Intel HD Audio + HDA Filter";
                }
            }
        }
    }
#ifdef NATIVE_X64_HOST
    else module_inventory(i,&p);
#endif
    return p;
}
#include "usb_inventory.h"
