// RK3588 PMU1. Start only a fully idle, powered-down domain. Never
// toggle a running domain or retune a parent clock owned by firmware.
enum { RK_CHAIN=1,RK_SETTLE,RK_MEM_OFF,RK_MEM_ON,RK_REPAIR,RK_BUS };
typedef struct {
    const RkIsland *island;
    uint64_t due,limit;
    unsigned phase,delay;
    uint16_t saved[2];
} RkPower;

// Power-controller children are indexed by reg, not their unit-address text.
// Validate the clock set independently of phandle values and list order.
static int rk_power_bind(RkPower *p,const void *dt,unsigned id){
    static const uint16_t vop[]={603,602,605},vo1[]={541,542,540,519,518,538,593};
    const uint16_t *ids=id==RK_VOP?vop:vo1;
    unsigned count=id==RK_VOP?3:7;
    int parent=fdt_node_offset_by_phandle(dt,rk.power_id),node=-1,n;
    *p=(RkPower){0};
    if(!rk.pmu||!rk.cru||parent<0||(id!=RK_VOP&&id!=RK_VO1))return 0;
    fdt_for_each_subnode(n,dt,parent){
        if(!enabled_node(dt,n)||!rk_cells(dt,n,"reg",1)||prop(dt,n,"reg")!=id)continue;
        if(node>=0)return 0;
        node=n;
    }
    const fdt32_t *c=rk_cells(dt,node,"clocks",2*count);
    if(!c||fdt_getprop(dt,node,"domain-supply",NULL)||fdt_getprop(dt,node,"power-domains",NULL))return 0;
    unsigned found=0;
    for(unsigned i=0;i<count;i++,c+=2){
        if(!rk_clock_source(c[0]))return 0;
        for(unsigned j=0;j<count;j++)if(fdt32_to_cpu(c[1])==ids[j])found|=1u<<j;
    }
    if(found!=(1u<<count)-1)return 0;
    p->island=id==RK_VOP?&rk_vop:&rk_vo1;
    return 1;
}
static void rk_power_restore(RkPower *p,int running){
    if(p->island==&rk_vo1){
        rk_regate(60,p->saved[1]);
        // Keep the HDMI bus and reference available. Return the temporary
        // security and HDCP clocks after the power handshake.
        rk_regate(59,p->saved[0]&(running?0x48:0xffff));
    }else if(!running){
        rk_regate(53,p->saved[1]);
        rk_regate(52,p->saved[0]);
    }
}
static int rk_power_clocks(RkPower *p){
    if(p->island==&rk_vo1){
        if(!rk_clocks(74,5)||(read32(rk.cru+0xb28)&10)||
           (read32(rk.cru+0xaec)&0x3f40)||(read32(rk.cru+0xaf0)&0x60))return 0;
        p->saved[0]=rk_ungate(59,0x127f);
        p->saved[1]=rk_ungate(60,0x60);
        if(rk_clocks(59,0x127f)&&rk_clocks(60,0x60))return 1;
    }else{
        if((read32(rk.cru+0xad0)&0x3f0)||(read32(rk.cru+0xad4)&0x308))return 0;
        p->saved[0]=rk_ungate(52,0x30f);
        p->saved[1]=rk_ungate(53,256);
        if(rk_clocks(52,0x30f)&&rk_clocks(53,256))return 1;
    }
    rk_power_restore(p,0);
    return 0;
}
static void rk_power_wait(RkPower *p,unsigned phase,uint64_t now){
    p->phase=phase;
    p->delay=20;
    p->limit=now+(hz+99)/100;
    p->due=now+(hz*20+999999)/1000000;
}
// Return true only when the caller must resume later. A refused request
// leaves the ordinary readiness checks in charge of the warm path.
static int rk_power_start(RkPower *p){
    const RkIsland *s=p->island;
    if(p->due)return 1;
    if(!s||!hz||(rk_fenced&s->repair)||(read32(rk.pmu+0x290)&s->repair)||
       !(read32(rk.pmu+0x150)&s->power)||(read32(rk.pmu+0x1a4)&s->power)||
       (read32(rk.pmu+0x10c+s->reg)&s->request)!=s->request||
       (read32(rk.pmu+0x118)&read32(rk.pmu+0x120)&s->idle)!=s->idle||
       !rk_power_clocks(p))return 0;
    int retained=!(read32(rk.pmu+0x1f8)&s->memory);
    rk_fenced|=s->repair;
    rk_bits(rk.pmu+0x150,s->power,0);
    if(read32(rk.pmu+0x150)&s->power){
        rk_power_restore(p,0);
        rk_fenced&=~s->repair;
        return 0;
    }
    rk_power_wait(p,retained?RK_CHAIN:RK_REPAIR,arm_ticks());
    return 1;
}
// No completion IRQ. Each one-shot samples one phase, with bounded backoff.
// A retained SRAM needs a separate off/on pulse after the chain settles.
static void rk_power_step(RkPower *p,uint64_t now){
    const RkIsland *s=p->island;
    uintptr_t b=rk.pmu;
    if(!p->due||now<p->due)return;
    switch(p->phase){
    case RK_CHAIN:
        if(!(read32(b+0x1f0)&s->memory))break;
        rk_power_wait(p,RK_SETTLE,arm_ticks());
        return;
    case RK_SETTLE:
        if(!(read32(b+0x1f0)&s->memory))goto failed;
        rk_bits(b+0x1a4,s->power,s->power);
        rk_power_wait(p,RK_MEM_OFF,arm_ticks());
        return;
    case RK_MEM_OFF:
        if(!(read32(b+0x1f8)&s->memory))break;
        rk_bits(b+0x1a4,s->power,0);
        if(read32(b+0x1a4)&s->power)goto failed;
        rk_power_wait(p,RK_MEM_ON,arm_ticks());
        return;
    case RK_MEM_ON:
        if(read32(b+0x1f8)&s->memory)break;
        rk_power_wait(p,RK_REPAIR,now);
        return;
    case RK_REPAIR:
        if(!(read32(b+0x290)&s->repair)||(read32(b+0x1f8)&s->memory))break;
        rk_bits(b+0x10c+s->reg,s->request,0);
        rk_power_wait(p,RK_BUS,arm_ticks());
        return;
    case RK_BUS:
        if((read32(b+0x118)|read32(b+0x120))&s->idle)break;
        if((read32(b+0x10c+s->reg)&s->request)||!(read32(b+0x290)&s->repair)||
           (read32(b+0x1f8)&s->memory))goto failed;
        rk_power_restore(p,1);
        rk_fenced&=~s->repair;
        p->due=0;
        return;
    }
    if(now<p->limit){
        if(p->delay<1000)p->delay*=2;
        p->due=now+(hz*p->delay+999999)/1000000;
        if(p->due>p->limit)p->due=p->limit;
        return;
    }
failed:
    // Never strand the SRAM in reset. Leave clocks on and fence MMIO
    // until reboot when a transition has not been acknowledged.
    if(p->phase==RK_MEM_OFF||p->phase==RK_MEM_ON)rk_bits(b+0x1a4,s->power,0);
    p->due=0;
}
