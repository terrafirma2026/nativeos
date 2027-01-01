// Direct links prepared by the bootloader. Clock masks and SPI numbers are
// properties of the root port. Each endpoint supplies its own match and BAR.
typedef struct {
    uint16_t domain,lanes,irq,gate32,gate33,gate34,pipe,bit;
} RkRoot;
static const RkRoot rk_roots[]={
    {0,4,292,0x21c1,0x1084,0x82,39,0},
    {3,1,277,0x01c1,0x8421,0x90,38,15},
    {4,1,282,0x01c1,0x0842,0xa1,38,13}
};
// Cache only device-tree offsets. Power and link state must be checked
// again when each endpoint binds. A repeated domain is ambiguous.
static int rk_bus[5];
static void rk_pci_discover(const void *dt){
    memset(rk_bus,0,sizeof rk_bus);
    int n=-1;
    while(arm_count<ARM_DEVICES&&(n=fdt_node_offset_by_compatible(dt,n,"rockchip,rk3588-pcie"))>=0){
        if(!enabled_node(dt,n))continue;
        uintptr_t base=reg_address(dt,n,0);
        if(!base)continue;
        device("PCIe",base,0x060400,spi(dt,n),NULL);
        const fdt32_t *domain=rk_cells(dt,n,"linux,pci-domain",1);
        if(!domain)continue;
        unsigned d=fdt32_to_cpu(*domain);
        if(d<sizeof rk_bus/sizeof *rk_bus)rk_bus[d]=rk_bus[d]?-1:n;
    }
}
typedef struct {uint32_t cls,id,bar,bytes;} RkMatch;
typedef struct {uintptr_t base,apb;uint32_t id,irq;} RkEndpoint;
static int rk_direct_dma(const void *dt,int n,unsigned rid){
    int len;
    const fdt32_t *map=fdt_getprop(dt,n,"iommu-map",&len);
    if(!map||len!=16||fdt32_to_cpu(map[0])!=rid||fdt32_to_cpu(map[2])!=rid||
       fdt32_to_cpu(map[3])!=4096||
       fdt_getprop(dt,n,"dma-ranges",NULL))return 0;
    int node=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(map[1]));
    uintptr_t smmu=rk_window(dt,node,0,0xfc900000,0x48);
    if(!smmu||fdt_node_check_compatible(dt,node,"arm,smmu-v3"))return 0;
    // This driver has direct DMA pages. Never change a firmware translation
    // or submit a transfer while enable or global bypass is being updated.
    return !((read32(smmu+0x20)|read32(smmu+0x24))&1)&&
           !(read32(smmu+0x44)&0x80100000);
}
static int rk_endpoint(uintptr_t cfg,uintptr_t mem,const RkMatch *match,RkEndpoint *out){
    uint32_t id=read32(cfg),cmd=read32(cfg+4);
    if(!(id&65535)||(id&65535)==65535||(match->id&&id!=match->id)||
       read32(cfg+8)>>8!=match->cls||
       (cmd&0x406)!=6||((read32(cfg+0x3c)>>8)&255)!=1)return 0;
    // A configured MSI or MSI-X route would suppress INTA.
    unsigned ptr=cmd&(1<<20)?read32(cfg+0x34)&255:0;
    for(unsigned i=0;ptr;i++){
        if(i>=48||ptr<64||(ptr&3))return 0;
        uint32_t cap=read32(cfg+ptr);
        if(((cap&255)==5&&(cap&(1u<<16)))||((cap&255)==17&&(cap>>31)))return 0;
        ptr=cap>>8&255;
    }
    uintptr_t reg=cfg+16+4*match->bar;
    uint32_t bar=read32(reg);
    if((bar&3)||((bar&4)&&read32(reg+4)))return 0;
    uint32_t addr=bar&~15u;
    if(addr<cfg+0x200000||addr>cfg+0x1000000-match->bytes||(addr&4095))return 0;
    // Region zero must map the complete register and doorbell window 1:1.
    if(read32(mem+4)!=0x80000000u||(read32(mem)&31)||read32(mem+12)||
       read32(mem+24)||read32(mem+8)!=read32(mem+20)||
       read32(mem+8)>addr||read32(mem+16)<addr+match->bytes-1)return 0;
    out->base=addr;
    out->id=id;
    return 1;
}
static int rk_pcie(const void *dt,const RkRoot *root,const RkMatch *match,RkEndpoint *out){
    unsigned d=root->domain;
    if(d>=sizeof rk_bus/sizeof *rk_bus||rk_bus[d]<=0)return 0;
    int n=rk_bus[d];
    uintptr_t dbi=rk_window(dt,n,0,0xa40000000ULL+d*0x400000,0x300224);
    uintptr_t apb=rk_window(dt,n,1,0xfe150000+d*0x10000,0x304);
    uintptr_t cfg=rk_window(dt,n,2,0xf0000000+d*0x1000000,0x100000);
    if(!dbi||!apb||!cfg||prop(dt,n,"num-lanes")!=root->lanes||
       named_spi(dt,n,"legacy")!=root->irq||!rk_ready(dt,n,RK_PCIE)||
       !rk_clocks(32,root->gate32)||!rk_clocks(33,root->gate33)||
       !rk_clocks(34,root->gate34)||!rk_clocks(root->pipe,1u<<root->bit)||
       !rk_direct_dma(dt,n,d<<12))return 0;
    if((read32(apb+0x300)&0x3003f)!=0x30011||(read32(dbi+4)&6)!=6)return 0;
    unsigned buses=read32(dbi+0x18)&65535,primary=buses&255,secondary=buses>>8;
    if((primary&&primary!=d*16)||secondary!=primary+1)return 0;
    // Borrow the I/O aperture for a single CFG0 transaction, then restore it.
    uintptr_t mem=dbi+0x300000,atu=mem+0x200;
    uint32_t saved[7];
    for(unsigned i=0;i<7;i++)saved[i]=read32(atu+4*i);
    if((saved[1]>>31)&&(saved[0]&31)!=2)return 0;
    write32(atu+4,0);
    if(read32(atu+4)>>31)return 0;
    write32(atu+8,cfg);
    write32(atu+12,0);
    write32(atu+16,cfg+0xfffff);
    write32(atu+20,secondary<<24);
    write32(atu+24,0);
    write32(atu,4);
    write32(atu+4,0x80000000);
    RkEndpoint endpoint={.apb=apb,.irq=root->irq};
    int ok=(read32(atu+4)>>31)&&rk_endpoint(cfg,mem,match,&endpoint);
    write32(atu+4,0);
    if(read32(atu+4)>>31)return 0;
    for(unsigned i=2;i<7;i++)write32(atu+4*i,saved[i]);
    write32(atu,saved[0]);
    write32(atu+4,saved[1]);
    if(read32(atu+4)!=saved[1]||!ok)return 0;
    *out=endpoint;
    return 1;
}
static int pci_nvme_endpoint(const void *dt,ArmNvme *out){
    static const RkMatch nvme={0x010802,0,0,8192};
    RkEndpoint e;
    if(!rk_pcie(dt,rk_roots,&nvme,&e))return 0;
    *out=(ArmNvme){e.base,e.id,e.irq,arm_count};
    return 1;
}
static void pci_nvme_unmask(void){
    write32(0xfe15001c,1u<<16); // legacy INTA on the direct M.2 link
}

static inline void rk_ethernet(const void *dt,int (*attach)(uintptr_t,unsigned,unsigned)){
    static const RkMatch nic={0x020000,0x812510ec,2,0x5000};
    for(unsigned i=1;i<sizeof rk_roots/sizeof *rk_roots;i++){
        RkEndpoint e;
        unsigned slot=arm_count;
        if(slot>=ARM_DEVICES||!rk_pcie(dt,rk_roots+i,&nic,&e))continue;
        device("Realtek 2.5 GbE",e.base,nic.cls,e.irq,NULL);
        arm_device[slot].id=e.id;
        if(attach(e.base,e.irq,slot))rk_bits(e.apb+0x1c,1,0);
    }
}
