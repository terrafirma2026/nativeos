#pragma once
typedef struct { uint32_t bits[8]; } UsbInterfaces;
static inline int usb_has(const UsbInterfaces *m,unsigned i){
    return i<256&&((m->bits[i>>5]>>(i&31))&1);
}
static inline void usb_mark(UsbInterfaces *m,unsigned i){
    m->bits[i>>5]|=1u<<(i&31);
}
static inline void usb_claim(UsbInterfaces *m,unsigned i){
    m->bits[i>>5]&=~(1u<<(i&31));
}
// A class owns its entire associated function, including idle alternates.
static inline int usb_remaining(UsbInterfaces *available,const uint8_t *a){
    unsigned n=usb_word(a+2);
    for(unsigned off=9;off<n;off+=a[off])if(a[off+1]==11){
        unsigned first=a[off+2],end=first+a[off+3];
        for(unsigned i=first;i<end;i++)if(!usb_has(available,i)){
            for(unsigned k=first;k<end;k++)usb_claim(available,k);
            break;
        }
    }
    for(unsigned i=0;i<8;i++)if(available->bits[i])return 1;
    return 0;
}
