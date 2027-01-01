// QuZ / 22000 CSR and UMAC layout. All MSI-X causes use explicit W1C.
// Slot 0 is RX queue zero. Slot 1 handles firmware and device events.
enum {
    FH_CAUSE=0x2800,FH_MASK=0x2804,HW_CAUSE=0x2808,HW_MASK=0x280c,
    AUTO_MASK=0x2810,RX_IVAR=0x2880,FH_IVAR=0x2890,HW_IVAR=0x28a0,
    FH_ERROR=1u<<21,FH_EVENTS=FH_ERROR|1u,
    HW_ERROR=0x220000c8u,HW_EVENTS=HW_ERROR|3u,
    CSR_EVENTS=0xa20000c9u
};
static unsigned irq_mode;
static void quz_mask(void){
    if(irq_mode==IRQ_MSIX){
        write_reg(FH_MASK,~0u);
        write_reg(HW_MASK,~0u);
    }
    write_reg(12,0);
    irq_mode=IRQ_NONE;
}
static bool quz_interrupts(void){
    if(irq_mode!=IRQ_MSIX){
        if(!quz_enable_irq())return false;
        write_reg(12,CSR_EVENTS);
        return reg32(12)==CSR_EVENTS;
    }
    // Firmware reset loses IVAR. Program it after MAC access, before CPU_RUN.
    write_reg(FH_MASK,~0u);
    write_reg(HW_MASK,~0u);
    write_reg(0x444,0x03005c00); // UREG_CHICK, 20-bit peripheral address
    write_reg(0x44c,1u<<25);
    base[RX_IVAR]=0x80;
    base[FH_IVAR+5]=0x81;
    for(unsigned bits=HW_EVENTS;bits;bits&=bits-1)
        base[HW_IVAR+__builtin_ctz(bits)]=0x81;
    write_reg(FH_CAUSE,~0u);
    write_reg(HW_CAUSE,~0u);
    write_reg(AUTO_MASK,3);
    if(!quz_enable_irq())return false;
    write_reg(FH_MASK,~(uint32_t)FH_EVENTS);
    write_reg(HW_MASK,~(uint32_t)HW_EVENTS);
    return !(reg32(FH_MASK)&FH_EVENTS)&&!(reg32(HW_MASK)&HW_EVENTS);
}
// Return the ALIVE indication independently of the cause register layout.
static int quz_ack(void){
    if(irq_mode==IRQ_MSIX){
        uint32_t fh=reg32(FH_CAUSE),hw=reg32(HW_CAUSE);
        if(fh==~0u||hw==~0u)return -1;
        write_reg(FH_CAUSE,fh&FH_EVENTS);
        write_reg(HW_CAUSE,hw&HW_EVENTS);
        if((fh&FH_ERROR)||(hw&HW_ERROR))return -1;
        write_reg(AUTO_MASK,3);
        return hw&1;
    }
    uint32_t cause=reg32(8);
    if(cause==~0u)return -1;
    write_reg(8,cause&CSR_EVENTS);
    if(cause&0x80000000u)write_reg(0x10,0x40030000u);
    if(cause&0x220000c0)return -1;
    if(irq_mode==IRQ_INTX)write_reg(12,CSR_EVENTS);
    return cause&1;
}
