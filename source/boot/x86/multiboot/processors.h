#pragma once
#include "core/cpu/topology.h"
// CPUID gives domain widths. ACPI decides which APIC IDs actually exist.
// The highest valid level includes any intermediate module or die bits.
typedef struct {unsigned smt,package;} CpuWidths;
static CpuWidths x86_widths(void){
    unsigned max=cpu_leaf(0,0).a,ext=cpu_leaf(0x80000000,0).a;
    const unsigned leaves[]={ext>=0x80000026?0x80000026:0,max>=31?31:0,max>=11?11:0};
    for(unsigned i=0;i<3;i++){
        if(!leaves[i])continue;
        CpuWidths w={0};
        unsigned level=0;
        for(;level<8;level++){
            CpuId c=cpu_leaf(leaves[i],level);
            unsigned type=(c.c>>8)&255,bits=c.a&31;
            if(!type||!(c.b&65535))break;
            if((!level&&type!=1)||bits<w.package){level=0;break;}
            if(!level)w.smt=bits;
            w.package=bits;
        }
        if(level>=2&&level<8)return w;
    }
    // No reliable SMT or socket boundaries. Keep one core per local APIC.
    return (CpuWidths){0,8};
}
static inline CpuLocation x86_location(CpuWidths w,unsigned id){
    unsigned low=(1u<<w.package)-1;
    return (CpuLocation){id>>w.package,(id&low)>>w.smt,id&((1u<<w.smt)-1),id};
}
static void madt_processors(CpuTopology *t,const uint8_t *m){
    unsigned bsp=cpu_leaf(1,0).b>>24;
    CpuWidths w=x86_widths();
    topology_init(t,x86_location(w,bsp));
    if(!m||bsp==255)return;
    unsigned n=u32le(m+4);
    for(unsigned off=44;off<n&&n-off>=2;){
        const uint8_t *r=m+off;
        if(r[1]<2||r[1]>n-off)break;
        unsigned id=255;
        if(r[0]==0&&r[1]>=8&&(u32le(r+4)&1))id=r[3];
        if(r[0]==9&&r[1]>=16&&(u32le(r+8)&1))id=u32le(r+4);
        // The real-mode worker entry and MSI destinations use 8-bit IDs.
        if(id<255)topology_add(t,x86_location(w,id));
        off+=r[1];
    }
}
