// System-specific policy. These checks constrain the generic drivers.
// Never infer permission to write from enumeration order or volume labels.
#ifndef OPTIPLEX_PROFILE_H
#define OPTIPLEX_PROFILE_H
#define LAB_FIRST 1911580672ULL
#define LAB_COUNT 41943040u
static const uint8_t lab_guid[]={0xc9,0xee,0x69,0xb9,0x29,0xb6,0xaf,0x48,0x98,0xcb,0xcf,0x13,0xf2,0xe1,0x12,0x17};
static int platform_boot_disk(const BootDisk *d){
    static const UINT8 dell_guid[16]={0xf0,0xe0,0x9c,0x8f,0x59,0x9a,0xd9,0x4c,
                                     0x87,0x53,0x8f,0x08,0xb0,0x62,0x09,0x8a};
    return same_bytes(dell_guid,d->guid,16)&&d->part==1&&d->first==2048&&
           d->count==532480&&d->bytes==512;
}
static int platform_power_allowed(unsigned stage,uint32_t controller){
    return stage==20&&controller==0x503015b7;
}
#endif
