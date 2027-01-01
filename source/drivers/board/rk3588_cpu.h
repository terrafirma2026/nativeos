// RK3588 CPU clock domains share one SCMI channel. Use the CPU nodes
// accepted by the PSCI walk. Missing clock data never disables a core.
#pragma once
#include "scmi_clock.h"
enum { RK_CLUSTERS=3 };
static const struct {uint8_t first,end,clock;} rk_cluster[RK_CLUSTERS]={
    {0,4,0},{4,6,2},{6,8,3}
};
static void rk_cpu_clocks(const void *dt,const int *nodes){
    for(unsigned i=0;i<RK_CLUSTERS;i++){
        unsigned first=rk_cluster[i].first,end=rk_cluster[i].end,id=rk_cluster[i].clock;
        fdt32_t ref=0;
        for(unsigned j=first;j<end;j++){
            if(!nodes[j])continue;
            const fdt32_t *clk=dt_cells(dt,nodes[j],"clocks",2);
            if(!clk||!clk[0]||(ref&&clk[0]!=ref)||fdt32_to_cpu(clk[1])!=id||
               fdt_node_check_compatible(dt,nodes[j],i?"arm,cortex-a76":"arm,cortex-a55")){
                ref=0;break;
            }
            ref=clk[0];
        }
        uintptr_t mem=rk_scmi_channel(dt,ref);
        if(!mem)continue;
        uint64_t rate=scmi_clock_read(mem,id,SCMI_RATE);
        if(rate<1000000||rate>UINT32_MAX)continue;
        unsigned mhz=(rate+500000)/1000000;
        for(unsigned j=first;j<end;j++)if(nodes[j]>0)arm_cpu[j].boot_mhz=mhz;
    }
}
