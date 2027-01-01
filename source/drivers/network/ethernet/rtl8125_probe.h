#pragma once
static int rtl_idle(uintptr_t base){
    if(((read32(base+0x40)>>20)&0x7cf)!=0x641||(read32(base+0x34)&0x1c000000))return 0;
    unsigned lo=read32(base),hi=read32(base+4)&65535;
    return !(lo&1)&&(lo|hi);
}
