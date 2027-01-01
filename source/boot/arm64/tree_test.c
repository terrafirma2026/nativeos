// Exercise the shared decoder without a particular board's firmware tree.
#include <assert.h>
#include <stdio.h>
#include "tree.h"

int main(void){
    static unsigned char dt[4096] __attribute__((aligned(8)));
    assert(!fdt_create_empty_tree(dt,sizeof dt));
    assert(!fdt_setprop_u32(dt,0,"#address-cells",1));
    assert(!fdt_setprop_u32(dt,0,"#size-cells",1));
    int ram=fdt_add_subnode(dt,0,"memory@10000000");
    assert(ram>=0&&!fdt_setprop_string(dt,ram,"device_type","memory"));
    fdt32_t ranges[]={cpu_to_fdt32(0x10000000),cpu_to_fdt32(0x8000000),
                      cpu_to_fdt32(0x20000000),cpu_to_fdt32(0x4000000)};
    assert(!fdt_setprop(dt,ram,"reg",ranges,sizeof ranges));
    assert(tree_ram(dt)==0xc000000&&reg_address(dt,ram,1)==0x20000000);
    assert(!reg_address(dt,ram,-1)&&!reg_address(dt,ram,2)&&!spi(dt,ram));
    assert(!fdt_setprop_string(dt,ram,"status","disabled")&&!tree_ram(dt));
    assert(!fdt_delprop(dt,ram,"status"));
    assert(!fdt_setprop(dt,ram,"reg",ranges,12)&&!tree_ram(dt));
    assert(!fdt_setprop_u32(dt,0,"#address-cells",2));
    assert(!fdt_setprop_u32(dt,0,"#size-cells",2));
    ram=fdt_path_offset(dt,"/memory@10000000");
    fdt64_t high[]={cpu_to_fdt64(1ULL<<32),cpu_to_fdt64(2ULL<<32)};
    assert(!fdt_setprop(dt,ram,"reg",high,sizeof high));
    assert(tree_ram(dt)==2ULL<<32&&reg_address(dt,ram,0)==1ULL<<32);
    high[0]=cpu_to_fdt64(UINT64_MAX-1);
    assert(!fdt_setprop(dt,ram,"reg",high,sizeof high));
    assert(!tree_ram(dt)&&!reg_address(dt,ram,0));
    puts("PASS ARM64 memory banks, disabled nodes and register bounds");
    int gic=fdt_add_subnode(dt,0,"gic");
    assert(gic>=0&&!fdt_setprop_string(dt,gic,"compatible","arm,gic-v3"));
    assert(!fdt_setprop_u32(dt,gic,"phandle",1));
    assert(!fdt_setprop_u32(dt,gic,"#interrupt-cells",4));
    assert(!fdt_setprop_u32(dt,0,"interrupt-parent",1));
    int dev=fdt_add_subnode(dt,0,"device");
    assert(dev>=0&&!fdt_setprop(dt,dev,"interrupt-names","rx\0tx",6));
    fdt32_t lines[]={0,cpu_to_fdt32(10),cpu_to_fdt32(4),0,0,cpu_to_fdt32(11),cpu_to_fdt32(4),0};
    assert(!fdt_setprop(dt,dev,"interrupts",lines,sizeof lines));
    assert(spi(dt,dev)==42&&named_spi(dt,dev,"rx")==42);
    assert(named_spi(dt,dev,"tx")==43&&spi_at(dt,dev,1)==43&&!spi_at(dt,dev,2));
    assert(!named_spi(dt,dev,"absent"));
    for(int i=0;i<4;i++){
        fdt32_t tmp=lines[i];
        lines[i]=cpu_to_fdt32(i==1?988:1);
        assert(!fdt_setprop(dt,dev,"interrupts",lines,sizeof lines));
        assert(!spi(dt,dev)&&!named_spi(dt,dev,"rx")&&named_spi(dt,dev,"tx")==43);
        lines[i]=tmp;
    }
    assert(!fdt_setprop(dt,dev,"interrupts",lines,12)&&!spi(dt,dev));
    assert(!fdt_setprop(dt,dev,"interrupts",lines,sizeof lines));
    assert(!fdt_setprop_u32(dt,dev,"interrupt-parent",2)&&!spi(dt,dev));
    assert(!fdt_setprop(dt,dev,"interrupt-parent",lines,8)&&!spi(dt,dev));
    assert(!fdt_delprop(dt,dev,"interrupt-parent"));
    assert(!fdt_setprop(dt,dev,"interrupts",lines,12));
    gic=fdt_node_offset_by_phandle(dt,1);
    assert(gic>0&&!fdt_setprop_u32(dt,gic,"#interrupt-cells",3));
    assert(!fdt_setprop_string(dt,gic,"compatible","arm,gic-400"));
    assert(spi(dt,dev)==42&&named_spi(dt,dev,"rx")==42&&!spi_at(dt,dev,1));
    assert(!fdt_setprop_string(dt,gic,"status","disabled")&&!spi(dt,dev));
    assert(!fdt_delprop(dt,gic,"status"));
    assert(!fdt_setprop_string(dt,gic,"compatible","other,controller")&&!spi(dt,dev));
    puts("PASS shared ARM64 interrupt lookup by index and name, trigger, bounds and parent");
}
