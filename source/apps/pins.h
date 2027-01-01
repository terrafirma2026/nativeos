#ifndef NATIVE_ELAPSED_PINS_H
#define NATIVE_ELAPSED_PINS_H
#include "../packages/seed/elapsed_pin.h"
#include "elapsed_pins.h"
static const unsigned char *elapsed_payload(unsigned version,unsigned *length){
    if(version==1){*length=sizeof elapsed_v1;return elapsed_v1;}
    if(version==2){*length=sizeof elapsed_v2;return elapsed_v2;}
    *length=0;return 0;
}
// The reviewed distribution pin permits the same release on a different
// host compiler. Signing a catalogue grants no authority to add code pins.
static inline const unsigned char *elapsed_pin(unsigned version,const unsigned char *bytes,unsigned length){
    unsigned n;
    const unsigned char *pin=elapsed_payload(version,&n);
    if(!pin||!bytes)return 0;
    if(n==length&&!__builtin_memcmp(bytes,pin,n))return pin;
    if(version==2&&length==sizeof elapsed_release_v2&&
       !__builtin_memcmp(bytes,elapsed_release_v2,length))return elapsed_release_v2;
    return 0;
}
#endif
