// Data-only Dell HDA preview limiter. The signed record cannot supply a pin,
// verb, address, command, DMA descriptor or a gain above the user's level.
#ifndef NATIVE_AUDIO_PROFILE_H
#define NATIVE_AUDIO_PROFILE_H
#include <stdint.h>
enum { HA_PROFILE_BYTES=32 };
static struct { unsigned speakers,headphones; } ha_caps;
static int ha_profile_valid(const uint8_t *p,unsigned n){
    // Magic, PCI vendor/device, class, Dell subsystem and codec IDs in LE.
    static const uint8_t fixed[24]={
        'N','H','A','2','5','5','v','1',0x86,0x80,0xf0,0xa2,0,0,3,4,
        0x28,0x10,0xa3,7,0x55,2,0xec,0x10
    };
    if(!p||n!=HA_PROFILE_BYTES)return 0;
    for(unsigned i=0;i<sizeof fixed;i++)if(p[i]!=fixed[i])return 0;
    for(unsigned i=26;i<n;i++)if(p[i])return 0;
    return (p[24]==30&&p[25]==20)||(p[24]==20&&p[25]==15);
}
// Core 0 publishes only the two allowed caps, never borrowed file data.
// An in-flight preview keeps its initial level until the next preview.
static void ha_profile_set(const uint8_t *p,unsigned n){
    int valid=ha_profile_valid(p,n);
    ha_caps.speakers=valid?p[24]:0;
    ha_caps.headphones=valid?p[25]:0;
}
static inline int ha_profile_target(uint32_t pci,uint32_t class_rev,uint32_t codec,unsigned combo){
    // ha_combo already checks the subsystem and all five physical pins.
    return pci==0xa2f08086&&(class_rev>>8)==0x040300&&codec==0x10ec0255&&combo;
}
static inline unsigned ha_profile_level(uint32_t pci,uint32_t class_rev,uint32_t codec,
                                        unsigned combo,unsigned pin,unsigned level){
    if(!ha_profile_target(pci,class_rev,codec,combo))return level;
    unsigned cap=pin==0x14?ha_caps.speakers:pin==0x21?ha_caps.headphones:0;
    return cap&&cap<level?cap:level;
}
#endif
