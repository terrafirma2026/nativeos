#pragma once
// Segment zero enumeration is shared by the 32- and 64-bit desktops.
enum {MAX_DEVICES=128};
#include "device.h"
static Device devices[MAX_DEVICES];
#include "../../platform/inventory.h"
static unsigned device_count,firmware_count;
#include "config.h"
static Device *pci_device(UINT32 key){
    for(unsigned i=0;i<device_count;i++)if(devices[i].key==key)return &devices[i];
    return NULL;
}
#include "index.h"
#include "bridge.h"
static uint8_t pci_parent[MAX_DEVICES];
static UINT64 pci_base(const Device *dev,unsigned i){
    if(!dev||i>5||!dev->bar[i]||(dev->bar[i]&1))return 0;
    UINT64 a=dev->bar[i]&~15u;
    if((dev->bar[i]&6)==4&&i<5)a|=(UINT64)dev->bar[i+1]<<32;
    return a;
}
#ifdef NATIVE_MULTIBOOT
#include "../../boot/x86/multiboot/bars.h"
#endif
static void pci_discover(void){
    UINT8 buses[256]={1},owners[256]={0};firmware_count=device_count;
    for(unsigned i=0;i<firmware_count;i++)buses[(devices[i].key>>16)&255]=1;
    for(unsigned b=0;b<256;b++)if(buses[b])for(unsigned s=0;s<32;s++){
        unsigned count=1;
        for(unsigned f=0;f<count;f++){
            UINT32 key=0x80000000u|(b<<16)|(s<<11)|(f<<8),id=pci_read(key,0);
            if(!(id&65535)||(id&65535)==65535)continue;
            UINT32 hdr=(pci_read(key,12)>>16)&255;
            if(!f&&(hdr&128))count=8;
            Device *d=pci_device(key);
            if(!d){
                if(device_count==MAX_DEVICES){hardware.pci_incomplete=1;continue;}
                d=&devices[device_count++];d->key=key;
            }
            if(d->id!=id)d->assigned=0;
            d->id=id;d->class_rev=pci_read(key,8);
            if((hdr&127)==1)buses[pci_secondary(owners,b,pci_read(key,24),d-devices)]=1;
            if(!(hdr&127)){
                for(unsigned j=0;j<6;j++){
                    UINT32 raw=pci_read(key,16+j*4);
                    if(raw!=d->bar[j])d->assigned=0;
                    d->bar[j]=raw;
                }
            }
            if(!d->assigned)__builtin_memset(d->length,0,sizeof d->length);
#ifdef NATIVE_MULTIBOOT
            if(!(hdr&127))mb_bars(d);
#endif
            PciCaps c=(pci_read(key,4)&0x100000)?pci_caps(key):(PciCaps){0};
            d->msi=c.complete?c.msi:0;
            d->msix=c.complete?c.msix:0;
        }
    }
    for(unsigned i=0;i<device_count;i++)pci_parent[i]=pci_upstream(owners,devices[i].key);
    pci_index();
}
