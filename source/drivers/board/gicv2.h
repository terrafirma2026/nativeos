static unsigned gic_ack(void){return read32(hw.cpu+12);}
static unsigned gic_id(unsigned ack){return ack&1023;}
static void gic_done(unsigned ack){
    __asm__ volatile("dsb sy":::"memory");
    write32(hw.cpu+16,ack);
}
// Route shared peripheral lines to the boot CPU. Private timer IRQs
// already belong to this core and have no writable target byte.
static void gic_enable(unsigned id){
    if(id>=32)*(volatile uint8_t *)(hw.gic+0x800+id)=1;
    write32(hw.gic+0x100+(id/32)*4,1u<<(id%32));
}
static int gic_route(unsigned id,int on){
    if(!hw.gic||!hw.cpu||id<32||id>=1020||id/32>(read32(hw.gic+4)&31))return 0;
    if(on)gic_enable(id);
    else write32(hw.gic+0x180+(id/32)*4,1u<<(id%32));
    __asm__ volatile("dsb sy":::"memory");
    return 1;
}
static int gic_start(void){
    if(!hw.gic||!hw.cpu)return 0;
    write32(hw.gic,1);
    write32(hw.cpu+4,255);write32(hw.cpu,1);
    gic_enable(30);
    return 1;
}
