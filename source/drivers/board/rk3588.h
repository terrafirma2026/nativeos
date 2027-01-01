// Common RK3588 resources. The PMU repair bits report powered domains.
// Accessing a clock-gated controller can abort the CPU before it returns.
typedef struct {uintptr_t pmu,cru;uint64_t cru_size;unsigned power_id,clock_id;} RkResources;
static RkResources rk;
static uintptr_t rk_window(const void *dt,int n,int index,uintptr_t address,unsigned length){
    uint64_t size=0;
    return enabled_node(dt,n)&&reg_range(dt,n,index,&size)==address&&size>=length?address:0;
}
static void rk_resources(const void *dt){
    int pmu=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-pmu");
    int cru=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-cru");
    rk.pmu=rk_window(dt,pmu,0,0xfd8d8000,0x294);
    rk.cru_size=0;
    rk.cru=enabled_node(dt,cru)?reg_range(dt,cru,0,&rk.cru_size):0;
    if(rk.cru!=0xfd7c0000||rk.cru_size<0x1000)rk.cru=rk.cru_size=0;
    int power=rk.pmu?fdt_subnode_offset(dt,pmu,"power-controller"):-1;
    rk.power_id=enabled_node(dt,power)&&!fdt_node_check_compatible(dt,power,"rockchip,rk3588-power-controller")
        &&prop(dt,power,"#power-domain-cells")==1?fdt_get_phandle(dt,power):0;
    rk.clock_id=rk.cru&&prop(dt,cru,"#clock-cells")==1?fdt_get_phandle(dt,cru):0;
}
// Device-tree IDs and PMU repair bits use different numbering. Check
// parent domains with their children before touching a peripheral.
enum { RK_GPU=12,RK_VDPU=21,RK_VOP=24,RK_VO1=26,RK_USB=31,RK_PHP=32,
       RK_PCIE=34,RK_NVM0=36,RK_AUDIO=38,RK_SDMMC=40 };
// PMU status uses one 32-bit word, requests use two masked 16-bit words.
typedef struct {
    unsigned repair,idle,memory;
    uint16_t power,request;
    uint8_t reg;
} RkIsland;
static const RkIsland rk_vop={1u<<16,3u<<13,1u<<25,2,3u<<13,0};
static const RkIsland rk_vo1={1u<<18,1u<<16,1u<<27,8,1,4};
static unsigned rk_fenced;
static inline int rk_island_ready(const RkIsland *s){
    return !(rk_fenced&s->repair)&&(read32(rk.pmu+0x290)&s->repair)&&
           !((read32(rk.pmu+0x120)|read32(rk.pmu+0x118))&s->idle)&&
           !(read32(rk.pmu+0x1f8)&s->memory)&&
           !(read32(rk.pmu+0x10c+s->reg)&s->request)&&
           !((read32(rk.pmu+0x150)|read32(rk.pmu+0x1a4))&s->power);
}
static inline int rk_powered(unsigned domain){
    if(!rk.pmu)return 0;
    unsigned repair,idle=0;
    switch(domain){
    case RK_GPU:
        // Unlike the display islands, the GPU has a separate regulator
        // and no SRAM reset bit. Only accept an existing powered handoff.
        return (read32(rk.pmu+0x290)&2)&&
               !((read32(rk.pmu+0x14c)|read32(rk.pmu+0x10c)|
                  read32(rk.pmu+0x118)|read32(rk.pmu+0x120))&1);
    case RK_VDPU: repair=1u<<9;idle=1u<<8;break;
    case RK_VOP: return rk_island_ready(&rk_vop);
    case RK_VO1: return rk_island_ready(&rk_vo1);
    case RK_USB: repair=1u<<25;idle=1u<<20;break;
    case RK_PCIE: case RK_PHP:
        repair=(1u<<20)|(domain==RK_PCIE?1u<<22:0);
        idle=1u<<21;break;
    case RK_NVM0:
        if(read32(rk.pmu+0x180)&(1u<<24))return 0;
        repair=1u<<23;idle=1u<<18;break;
    case RK_AUDIO:
        return (read32(rk.pmu+0x290)&(1u<<19))&&!(read32(rk.pmu+0x1f8)&(1u<<28))&&
               !((read32(rk.pmu+0x118)|read32(rk.pmu+0x120))&(1u<<17))&&
               !(read32(rk.pmu+0x110)&2)&&!((read32(rk.pmu+0x150)|read32(rk.pmu+0x1a4))&16);
    case RK_SDMMC: repair=1u<<26;break;
    default:return 0;
    }
    return (read32(rk.pmu+0x290)&repair)==repair&&(!idle||!(read32(rk.pmu+0x120)&idle));
}
static int rk_clocks(unsigned gate,unsigned bits){
    return rk.cru&&!(read32(rk.cru+0x800+4*gate)&bits);
}
// Rockchip masked registers use upper-half write enables.
static void rk_bits(uintptr_t reg,unsigned mask,unsigned value){
    write32(reg,mask<<16|value);
}
static const fdt32_t *rk_cells(const void *dt,int n,const char *key,unsigned count){
    int len;
    const fdt32_t *p=n>=0?fdt_getprop(dt,n,key,&len):NULL;
    return p&&len==4*count?p:NULL;
}
static int rk_domain(const void *dt,int n,unsigned domain){
    const fdt32_t *pd=rk_cells(dt,n,"power-domains",2);
    return rk.power_id&&pd&&fdt32_to_cpu(pd[0])==rk.power_id&&fdt32_to_cpu(pd[1])==domain;
}
static inline int rk_ready(const void *dt,int n,unsigned domain){
    return rk_domain(dt,n,domain)&&rk_powered(domain);
}
static inline int rk_clock_source(fdt32_t id){
    return rk.clock_id&&fdt32_to_cpu(id)==rk.clock_id;
}
// Claim only gated leaf clocks. Restore just those bits on failure or detach.
static inline unsigned rk_ungate(unsigned gate,unsigned bits){
    uintptr_t reg=rk.cru+0x800+4*gate;
    unsigned changed=read32(reg)&bits;
    if(changed)rk_bits(reg,changed,0);
    return changed;
}
static inline void rk_regate(unsigned gate,unsigned changed){
    if(changed)rk_bits(rk.cru+0x800+4*gate,changed,changed);
}
// Read the existing GPLL or CPLL without retuning any shared clock.
static inline uint64_t rk_pll_hz(unsigned cpll){
    uintptr_t b=rk.cru+(cpll?0x1a0:0x1c0);
    unsigned mode=(read32(rk.cru+0x280)>>(cpll?8:2))&3;
    if(!mode)return 24000000;
    if(mode!=1||!(read32(b+24)&0x8000))return 0;
    unsigned cfg=read32(b+4),p=cfg&63,m=read32(b)&1023;
    if(!m||!p||(cfg&0x2000))return 0;
    unsigned k=(m<<16)+(int16_t)read32(b+8);
    return 24000000ull*k/((uint64_t)p<<(16+((cfg>>6)&7)));
}
