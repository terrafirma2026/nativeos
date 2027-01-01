// Valhall CSF v10 GPU_CONTROL. Cache operations do not require the
// command-stream microcontroller. Do not reset or interrupt a running GPU.
enum { MALI_FAULT=3, MALI_POWER=1u<<10, MALI_CLEAN=1u<<17 };
enum { MALI_IDLE, MALI_UP, MALI_FLUSH, MALI_DOWN, MALI_FENCED };
typedef struct {
    uintptr_t base;
    uint64_t shaders,l2;
    volatile uint64_t due;
    unsigned id,mmu,spaces,irq,phase,count,coherency;
    volatile unsigned event;
    const char *result;
} MaliCsf;
static uint64_t mali_pair(uintptr_t p){
    uint32_t lo=read32(p);
    return lo|((uint64_t)read32(p+4)<<32);
}
// Counter registers are two 32-bit reads. A carry between halves
// invalidates the first low word. One retry handles that boundary.
static uint64_t mali_cycles(const MaliCsf *m){
    uintptr_t p=m->base+0x90;
    uint32_t hi=read32(p+4),lo=read32(p),end=read32(p+4);
    if(hi!=end)lo=read32(p);
    return ((uint64_t)end<<32)|lo;
}
static int mali_identify(MaliCsf *m){
    uintptr_t b=m->base;
    unsigned id=read32(b);
    // Arch 10.8, product 7. Keep both revision fields for diagnostics.
    if((id&0xff0f0000)!=0xa8070000)return 0;
    unsigned mmu=read32(b+0x14),va=mmu&255,pa=(mmu>>8)&255,spaces=read32(b+0x18);
    uint64_t shaders=mali_pair(b+0x100),l2=mali_pair(b+0x120);
    if(va<32||va>48||pa<32||pa>48||!(spaces&1)||(spaces>>16)||
       !shaders||shaders==UINT64_MAX||!(l2&1)||l2==UINT64_MAX)return 0;
    m->id=id;m->shaders=shaders;m->l2=l2;m->mmu=mmu;m->spaces=spaces;
    return 1;
}
static int mali_unused(const MaliCsf *m){
    uintptr_t b=m->base;
    if(m->l2!=1||read32(b+0x34)||read32(b+0x700)||read32(b+0x704))return 0;
    // GPU, job and address-space IRQ lines must all be idle.
    if(read32(b+0x28)||read32(b+0x20)||read32(b+0x1008)||read32(b+0x1000)||
       read32(b+0x2008)||read32(b+0x2000))return 0;
    for(unsigned off=0;off<=32;off+=16)
        if(mali_pair(b+0x140+off)||mali_pair(b+0x200+off)||mali_pair(b+0x240+off))return 0;
    for(unsigned bits=m->spaces;bits;bits&=bits-1){
        uintptr_t as=b+0x2400+64*__builtin_ctz(bits);
        if(read32(as+0x28)||mali_pair(as)||(read32(as+0x30)&15)>1)return 0;
    }
    return 1;
}
// Only the foreground advances the state. Every stage has a one-shot
// deadline and must receive its own completion before the next write.
static void mali_issue(MaliCsf *m,unsigned phase){
    uintptr_t b=m->base;
    unsigned done=phase==MALI_FLUSH?MALI_CLEAN:MALI_POWER;
    m->phase=phase;
    m->due=arm_ticks()+(hz+49)/50;
    write32(b+0x28,MALI_FAULT|done);
    if(phase==MALI_FLUSH)write32(b+0x30,0x304); // clean and invalidate L2
    else write32(b+(phase==MALI_UP?0x1a0:0x1e0),1);
}
static int mali_interrupt(MaliCsf *m){
    uintptr_t b=m->base;
    unsigned status=read32(b+0x2c)&(MALI_FAULT|MALI_POWER|MALI_CLEAN);
    if(!status)return 0;
    write32(b+0x28,0);
    write32(b+0x24,status|((status&MALI_POWER)?1u<<9:0));
    __atomic_fetch_or(&m->event,status,__ATOMIC_RELEASE);
    return 1;
}
// A lost completion leaves the controller quarantined until reboot.
// Do not gate clocks or issue another operation with an unknown owner.
static void mali_finish(MaliCsf *m,const char *error){
    write32(m->base+0x28,0);
    if(!gic_route(m->irq,0))error="IRQ shutdown failed";
    m->due=0;
    m->event=0;
    if(!error){
        write32(m->base+0x304,m->coherency);
        if(read32(m->base+0x304)!=m->coherency)error="coherency restore failed";
        else m->count++;
    }
    m->phase=error?MALI_FENCED:MALI_IDLE;
    m->result=error?error:"L2 cycle passed";
}
static const char *mali_cache_start(MaliCsf *m){
    if(m->phase==MALI_FENCED)return m->result;
    if(m->due)return "in progress";
    if(!m->id||!m->irq||!hz)return "unavailable";
    if(!mali_unused(m))return "busy";
    if(!gic_route(m->irq,1))return "IRQ unavailable";
    m->coherency=read32(m->base+0x304);
    write32(m->base+0x304,31); // non-coherent, no memory traffic
    if((read32(m->base+0x304)&31)!=31){
        write32(m->base+0x304,m->coherency);
        gic_route(m->irq,0);
        return "coherency unavailable";
    }
    m->result="in progress";
    mali_issue(m,MALI_UP);
    return m->result;
}
static void mali_step(MaliCsf *m){
    unsigned status=__atomic_exchange_n(&m->event,0,__ATOMIC_ACQUIRE);
    if(!status){
        if(arm_ticks()>=m->due)mali_finish(m,"IRQ timeout");
        return;
    }
    uintptr_t b=m->base;
    if((status&MALI_FAULT)||(read32(b+0x20)&MALI_FAULT)){
        mali_finish(m,"GPU fault");return;
    }
    unsigned expected=m->phase==MALI_FLUSH?MALI_CLEAN:MALI_POWER;
    if(status!=expected||mali_pair(b+0x220)||mali_pair(b+0x160)!=(m->phase!=MALI_DOWN)){
        mali_finish(m,"unexpected cache state");return;
    }
    if(m->phase==MALI_DOWN)mali_finish(m,NULL);
    else mali_issue(m,m->phase+1);
}
