#include "core/cpu/topology.h"
// Preserve a usable foreground CPU even if MP Services is incomplete.
static void processors_read(CpuTopology *t,EFI_MP_SERVICES_PROTOCOL *mp,unsigned bsp){
    UINTN total=0,on=0,boot=0;
    *t=(CpuTopology){.count=1,.cores=1,.packages=1,.location={{.apic=bsp}}};
    if(!mp||
       EFI_ERROR(mp->GetNumberOfProcessors(mp,&total,&on))||!on||on>total||
       EFI_ERROR(mp->WhoAmI(mp,&boot))||boot>=total)return;
    // Read the BSP first even if firmware enumerates a sibling before it.
    for(UINTN n=0;n<total&&t->count<CPU_LIMIT;n++){
        UINTN i=!n?boot:n==boot?0:n;
        EFI_PROCESSOR_INFORMATION p={0};
        if(EFI_ERROR(mp->GetProcessorInfo(mp,i,&p))||p.ProcessorId>=255||
           (p.StatusFlag&7)!=(!n?7:6)){
            if(!n)return;
            continue;
        }
        CpuLocation loc={p.Location.Package,p.Location.Core,p.Location.Thread,p.ProcessorId};
        if(!n){
            if(loc.apic!=bsp)return;
            t->location[0]=loc;
        }else topology_add(t,loc);
    }
}
