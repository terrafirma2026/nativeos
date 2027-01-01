// Clocks, power and link training come from firmware.
#include "designware.h"
#include "drivers/network/ethernet/rtl8125_probe.h"
typedef struct {
    uint16_t domain,lanes,irq,gate32,gate33,gate34,pipe,bit;
} RkRoot;
static const RkRoot rk_roots[]={
    {0,4,292,0x21c1,0x1084,0x82,39,0},
    {3,1,277,0x01c1,0x8421,0x90,38,15},
    {4,1,282,0x01c1,0x0842,0xa1,38,13}
};
// Cache tree offsets and one-based bridge slots. Power and link state must be checked
// again when each endpoint binds. A repeated domain is ambiguous.
static int rk_bus[5];
static uint8_t rk_parent[5];
static void rk_pci_discover(const void *dt){
    memset(rk_bus,0,sizeof rk_bus);
    int n=-1;
    while(arm_count<ARM_DEVICES&&(n=fdt_node_offset_by_compatible(dt,n,"rockchip,rk3588-pcie"))>=0){
        if(!enabled_node(dt,n))continue;
        uintptr_t base=reg_address(dt,n,0);
        if(!base)continue;
        device("PCIe",base,0x060400,spi(dt,n),NULL);
        const fdt32_t *domain=dt_cells(dt,n,"linux,pci-domain",1);
        if(!domain)continue;
        unsigned d=fdt32_to_cpu(*domain);
        if(d<sizeof rk_bus/sizeof *rk_bus){
            rk_bus[d]=rk_bus[d]?-1:n;
            rk_parent[d]=arm_count;
        }
    }
}
typedef struct {uintptr_t base,apb;uint32_t id,irq;uint16_t bdf,parent;} RkEndpoint;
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
static int rk_port(const void *dt,int n,unsigned domain,DwPort *port){
    const fdt32_t *bus=dt_cells(dt,n,"bus-range",2);
    unsigned first=domain*16;
    if(!bus||fdt32_to_cpu(bus[0])!=first||fdt32_to_cpu(bus[1])!=first+15)return 0;
    port->buses=first|((first+1)<<8)|((first+15)<<16);
    // Only the identity-mapped non-prefetchable 32-bit range belongs here.
    int len;
    const fdt32_t *p=fdt_getprop(dt,n,"ranges",&len);
    if(!p||len%28)return 0;
    for(;len>0;p+=7,len-=28){
        if(fdt32_to_cpu(p[0])!=0x02000000)continue;
        uint32_t start=fdt32_to_cpu(p[2]),size=fdt32_to_cpu(p[6]);
        if(port->range.first||p[1]||p[3]||p[5]||p[2]!=p[4]||!size||
           ((start|size)&0xfffff)||start<port->cfg+0x200000||
           (uint64_t)start+size>port->cfg+0x1000000)return 0;
        port->range=(PciRange){start,start+size-1};
    }
    return port->range.first!=0;
}
static int rk_pcie(const void *dt,const RkRoot *root,const PciMatch *match,int claim,RkEndpoint *out){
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
    DwPort port={.dbi=dbi,.cfg=cfg};
    if((read32(apb+0x300)&0x3003f)!=0x30011||!rk_port(dt,n,d,&port))return 0;
    RkEndpoint e={.apb=apb,.irq=root->irq,.bdf=port.buses&0xff00,.parent=rk_parent[d]};
    e.base=dw_endpoint(port,match,claim,&e.id);
    if(!e.base)return 0;
    *out=e;
    return 1;
}
#include "drivers/storage/nvme/pci.h"
static uintptr_t pci_nvme_endpoint(const void *dt,int selected,ArmNvme *out){
    RkEndpoint e;
    if(!rk_pcie(dt,rk_roots,&nvme_pci,selected,&e))return 0;
    *out=(ArmNvme){selected?e.base:0,e.id,e.irq,arm_count,e.bdf,e.parent};
    return e.base;
}
static void pci_nvme_unmask(void){
    write32(0xfe15001c,1u<<16); // legacy INTA on the direct M.2 link
}

static inline void rk_ethernet(const void *dt,int (*attach)(uintptr_t,unsigned,unsigned)){
    static const PciMatch nic={0x020000,0x812510ec,2,0x5000,rtl_idle};
    for(unsigned i=1;i<sizeof rk_roots/sizeof *rk_roots;i++){
        RkEndpoint e;
        unsigned slot=arm_count;
        if(slot>=ARM_DEVICES||!rk_pcie(dt,rk_roots+i,&nic,1,&e))continue;
        device("Realtek 2.5 GbE",e.base,nic.cls,e.irq,NULL);
        arm_device[slot].id=e.id;arm_device[slot].bdf=e.bdf;arm_device[slot].parent=e.parent;
        if(attach(e.base,e.irq,slot))rk_bits(e.apb+0x1c,1,0);
    }
}
