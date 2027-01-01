// Common RK3588 resources. The PMU repair bits report powered domains.
// Accessing a clock-gated controller can abort the CPU before it returns.
typedef struct {uintptr_t pmu,cru;} RkResources;
static RkResources rk;
static uintptr_t rk_window(const void *dt,int n,int index,uintptr_t address,unsigned length){
    uint64_t size=0;
    return enabled_node(dt,n)&&reg_range(dt,n,index,&size)==address&&size>=length?address:0;
}
static void rk_resources(const void *dt){
    int pmu=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-pmu");
    int cru=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-cru");
    rk.pmu=rk_window(dt,pmu,0,0xfd8d8000,0x294);
    rk.cru=rk_window(dt,cru,0,0xfd7c0000,0x1000);
}
static int rk_powered(unsigned repair,unsigned idle){
    return rk.pmu&&(read32(rk.pmu+0x290)&repair)==repair&&!(read32(rk.pmu+0x120)&idle);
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
