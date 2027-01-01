#include "layout.h"
#include "../../boot/arm64/tree.h"
#include "../../display/frame.h"
typedef struct {
    uintptr_t uart,gic,redist;
    uint64_t redist_size,ram;
    unsigned uart_irq,psci,cpus,rng,console;
    int cpu_node[ARM_CPUS];
    uint8_t keys[64];
    Display fb;
} RkBoard;
static unsigned board_mpidr(unsigned id){
#ifdef ARM_VIRT_TEST
    return id;
#else
    return id<<8;
#endif
}
static int console_node(const void *dt){
    int n,c=fdt_path_offset(dt,"/chosen");
    const char *s=c<0?NULL:fdt_getprop(dt,c,"stdout-path",&n);
    if(!s||n<=1||s[n-1])return -1;
    int len=0;
    while(len<n&&s[len]&&s[len]!=':')len++;
    return len?fdt_path_offset_namelen(dt,s,len):-1;
}
static void rk_cpu_nodes(const void *dt,RkBoard *b){
    b->cpus=0;
    memset(b->cpu_node,0,sizeof b->cpu_node);
    int cpus=fdt_path_offset(dt,"/cpus"),node;
    if(cpus>=0)fdt_for_each_subnode(node,dt,cpus){
        if(!enabled_node(dt,node)||!match(dt,node,"device_type","cpu")||
            !match(dt,node,"enable-method","psci"))continue;
        int n;
        const fdt32_t *reg=fdt_getprop(dt,node,"reg",&n);
        if(!reg||(n!=4&&n!=8))continue;
        uint64_t affinity=cells(reg,n/4);
        for(unsigned i=0;i<ARM_CPUS;i++)if(affinity==board_mpidr(i)){
            b->cpu_node[i]=b->cpu_node[i]?-1:node;
            if(i)b->cpus|=1u<<i;
            break;
        }
    }
}
static int rk_discover(const void *dt,RkBoard *b){
    if(!dt||fdt_check_header(dt))return 0;
    b->console=tree_console(dt,fdt_path_offset(dt,"/chosen"),b->keys);
    int uart=console_node(dt);
#ifdef ARM_VIRT_TEST
    if(fdt_node_check_compatible(dt,0,"linux,dummy-virt")||
       fdt_node_check_compatible(dt,uart,"arm,pl011"))return 0;
#else
    if(fdt_node_check_compatible(dt,0,"xunlong,orangepi-5-plus")||
       fdt_node_check_compatible(dt,0,"rockchip,rk3588"))return 0;
    if(!enabled_node(dt,uart))uart=fdt_path_offset(dt,"serial2");
    if(!enabled_node(dt,uart)||fdt_node_check_compatible(dt,uart,"snps,dw-apb-uart")||
       prop(dt,uart,"reg-io-width")!=4||prop(dt,uart,"reg-shift")!=2)return 0;
#endif
    int g=fdt_node_offset_by_compatible(dt,-1,"arm,gic-v3");
    if(!enabled_node(dt,g))return 0;
    uint64_t dist=0,port=0;
    b->gic=reg_range(dt,g,0,&dist);
    b->redist=reg_range(dt,g,1,&b->redist_size);
    b->uart=reg_range(dt,uart,0,&port);
    if(dist<0x10000||port<0x20)return 0;
    b->uart_irq=spi(dt,uart);
    if(!b->gic||!b->redist||b->redist_size<0x20000||!b->uart||!b->uart_irq)return 0;
    int p=fdt_node_offset_by_compatible(dt,-1,"arm,psci-0.2");
    if(p<0)p=fdt_node_offset_by_compatible(dt,-1,"arm,psci-1.0");
    if(enabled_node(dt,p))b->psci=match(dt,p,"method","smc")?1:match(dt,p,"method","hvc")?2:0;
    rk_cpu_nodes(dt,b);
    b->ram=tree_ram_span(dt,ARM_RAM_BASE,ARM_DMA_END);
    return b->ram!=0;
}
