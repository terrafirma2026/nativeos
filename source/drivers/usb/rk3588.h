#pragma once
// Both USB 2 and USB 3 share the RK3588 USB power domain.
static int rk_usb_power(const void *dt,int n){
    const fdt32_t *pd=rk_cells(dt,n,"power-domains",2);
    if(!pd||fdt32_to_cpu(pd[1])!=31)return 0;
    int power=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(pd[0]));
    return rk.pmu&&enabled_node(dt,power)&&rk_window(dt,fdt_parent_offset(dt,power),0,rk.pmu,0x294)&&
           rk_powered(1u<<25,1u<<20);
}
