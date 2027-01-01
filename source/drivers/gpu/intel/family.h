#ifndef NATIVE_GPU_FAMILY_H
#define NATIVE_GPU_FAMILY_H
// PCI vendor + device IDs, independent of board, OEM and CPU stepping.
// https://github.com/torvalds/linux/blob/master/include/drm/intel/pciids.h
static inline int skylake_graphics(unsigned id){
    if((id&65535)!=0x8086)return 0;
    switch(id>>16){
    case 0x1902:case 0x1906:case 0x190a:case 0x190b:case 0x190e:
    case 0x1913:case 0x1915:case 0x1917:
    case 0x1912:case 0x1916:case 0x191a:case 0x191b:case 0x191d:case 0x191e:case 0x1921:
    case 0x1923:case 0x1926:case 0x1927:case 0x192a:case 0x192b:case 0x192d:
    case 0x1932:case 0x193a:case 0x193b:case 0x193d:return 1;
    default:return 0;
    }
}
// Independent capability boundary for the desktop display write paths.
static inline int skylake_programmable(unsigned id){return id==0x19128086;}
#endif
