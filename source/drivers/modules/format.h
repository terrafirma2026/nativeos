#pragma once
#include "apps/x64/image.h"
#if defined(NATIVE_USB_MODULES) && defined(__i386__)
#define DRIVER_EXT ".nx32"
#define DRIVER_ARCH "32"
#elif defined(NATIVE_USB_MODULES) && defined(__aarch64__)
#define DRIVER_EXT ".nxaa"
#define DRIVER_ARCH "AA"
#else
#define DRIVER_EXT ".nx64"
#endif
static inline int driver_image(const uint8_t *file,unsigned n,unsigned *entry){
#ifdef NATIVE_USB_MODULES
    if(!nx_image(file,n,entry,DRIVER_ARCH[0],DRIVER_ARCH[1]))return 0;
#ifdef __aarch64__
    if(*entry&3)return 0;
#endif
    const uint8_t *body=file+NX64_HEADER;
    // Position-independent code, no x86-64 pointer records.
    return n==NX64_HEADER+nx_u16(body+4)+1+nx_u16(body+6);
#else
    return nx64_image(file,n,entry);
#endif
}
