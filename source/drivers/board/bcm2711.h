unsigned arm_temperature(void){
    if(!hw.avs)return 0;
    uint32_t status=read32(hw.avs+0x200);
    if(!(status&(1<<16)))return 0;
    int64_t milli=hw.offset+(int64_t)hw.slope*(status&1023);
    return milli>0&&milli<150000?(milli+500)/1000:0;
}
const char *arm_power(int off){
    if(!hw.pm)return "Power controller unavailable";
    uintptr_t p=hw.pm;
    uint32_t state=read32(p+0x20)&~0x555u;
    write32(p+0x20,0x5a000000|state|(off?0x555:0));
    write32(p+0x24,0x5a00000a);
    write32(p+0x1c,0x5a000020|(read32(p+0x1c)&~0x30u));
    __asm__ volatile("dsb sy":::"memory");
    for(;;)__asm__ volatile("wfi");
}
