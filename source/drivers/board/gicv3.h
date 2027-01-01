// GICv3 Group 1, affinity routing. The boot core owns device interrupts.
static unsigned affinity(void){
    uint64_t mpidr;
    __asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));
    return (mpidr&0xffffff)|((mpidr>>8)&0xff000000u);
}
static unsigned gic_ack(void){
    uint64_t id;
    __asm__ volatile("mrs %0,icc_iar1_el1; dsb sy":"=r"(id)::"memory");
    return id&0xffffff;
}
static unsigned gic_id(unsigned ack){return ack;}
static void gic_done(unsigned id){
    __asm__ volatile("dsb sy; msr icc_eoir1_el1,%0; isb"::"r"((uint64_t)id):"memory");
}
static int gic_ready(uintptr_t p,uint32_t mask){
    uint64_t limit=arm_ticks()+hz/100;
    do{if(!(read32(p)&mask))return 1;}while(arm_ticks()<limit);
    return 0;
}
static int gic_local(void){
    unsigned aff=affinity();
    uintptr_t r=hw.redist;
    for(;;){
        if(r-hw.redist>hw.redist_size-0x20000)return 0;
        if(read32(r+12)==aff)break;
        unsigned type=read32(r+8);
        if(type&16)return 0;
        r+=type&2?0x40000:0x20000;
    }
    write32(r+20,read32(r+20)&~2u);
    if(!gic_ready(r+20,4))return 0;
    // PPI 14 is the physical one-shot timer. SGI 1 wakes a worker.
    uintptr_t sgi=r+0x10000;
    unsigned bits=aff?2:1u<<30;
    write32(sgi+0x80,read32(sgi+0x80)|bits);
    *(volatile uint8_t *)(sgi+0x400+(aff?1:30))=0x90;
    write32(sgi+0x100,bits);
    __asm__ volatile("dsb sy; msr icc_sre_el1,%0; isb; msr icc_pmr_el1,%1;"
                     "msr icc_ctlr_el1,xzr; msr icc_igrpen1_el1,%0; isb"
                     ::"r"(1UL),"r"(255UL):"memory");
    return 1;
}
// A driver that loses its MMIO bus can mask an already routed SPI in
// the interrupt handler. Wait for the distributor only in foreground.
static void gic_mask(unsigned id){
    write32(hw.gic+0x180+id/32*4,1u<<(id%32));
}
static int gic_route(unsigned id,int on){
    uintptr_t d=hw.gic;
    if(id<32||id>=1020||id/32>(read32(d+4)&31))return 0;
    unsigned word=id/32*4,bit=1u<<(id%32);
    gic_mask(id);
    if(!gic_ready(d,1u<<31))return 0;
    if(!on)return 1;
    write32(d+0x80+word,read32(d+0x80+word)|bit);
    *(volatile uint8_t *)(d+0x400+id)=0xa0;
    *(volatile uint64_t *)(d+0x6000+8*id)=0;
    __asm__ volatile("dsb sy":::"memory");
    write32(d+0x100+word,bit);
    return 1;
}
static int gic_start(void){
    uintptr_t d=hw.gic;
    write32(d,0);
    if(!gic_ready(d,1u<<31))return 0;
    write32(d,0x10);
    if(!gic_ready(d,1u<<31))return 0;
    write32(d,0x12);
    return gic_ready(d,1u<<31)&&gic_local();
}
static inline void worker_signal(unsigned target){
    // Both Aff0 and Aff1 layouts use one target per SGI.
    unsigned aff=target-1;
    uint64_t value=(1ULL<<24)|((aff&0xff00u)<<8)|(1u<<(aff&15));
    __asm__ volatile("dsb ishst; msr icc_sgi1r_el1,%0; isb"::"r"(value):"memory");
}
static unsigned worker_target(void){return gic_local()?affinity()+1:0;}
static int worker_wake(void){
    __asm__ volatile("dsb sy; wfi":::"memory");
    unsigned id=gic_ack();
    if(id<1020)gic_done(id);
    return id==1;
}
