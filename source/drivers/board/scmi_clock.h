#pragma once
// SCMI clock attributes on the synchronous Arm SMC transport. Boot core
// only. Never replace an in-flight request or change a firmware clock.
static int scmi_clock_on(uintptr_t mem,uint32_t id){
    static unsigned token;
    if((read32(mem+4)&3)!=1)return 0;
    unsigned header=((++token&1023)<<18)|(0x14<<10)|3;
    write32(mem+4,0);
    write32(mem+16,0);
    write32(mem+20,8);
    write32(mem+24,header);
    write32(mem+28,id);
    dma_release();
    if(arm_smccc(0x82000010,0,0,NULL))return 0;
    dma_acquire();
    unsigned size=read32(mem+20);
    return (read32(mem+4)&3)==1&&size>=12&&size<=232&&
           read32(mem+24)==header&&!read32(mem+28)&&(read32(mem+32)&1);
}
static int rk_scmi_clocks(const void *dt,int node,unsigned first,unsigned second){
    int bytes;
    const fdt32_t *clocks=fdt_getprop(dt,node,"clocks",&bytes);
    if(!clocks||hw.psci!=1||bytes<8||fdt32_to_cpu(clocks[1])!=first)return 0;
    if(second&&(bytes<16||clocks[0]!=clocks[2]||fdt32_to_cpu(clocks[3])!=second))return 0;
    int protocol=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(clocks[0]));
    int bus=fdt_parent_offset(dt,protocol);
    if(!enabled_node(dt,protocol)||prop(dt,protocol,"reg")!=0x14||prop(dt,protocol,"#clock-cells")!=1||
       !enabled_node(dt,bus)||fdt_node_check_compatible(dt,bus,"arm,scmi-smc")||
       prop(dt,bus,"arm,smc-id")!=0x82000010)return 0;
    int n=fdt_node_offset_by_phandle(dt,prop(dt,bus,"shmem"));
    uintptr_t mem=rk_window(dt,n,0,0x10f000,256);
    if(!mem||fdt_node_check_compatible(dt,n,"arm,scmi-shmem"))return 0;
    return scmi_clock_on(mem,first)&&(!second||scmi_clock_on(mem,second));
}
