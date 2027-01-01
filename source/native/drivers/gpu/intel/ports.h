// Skylake + Sunrise Point. The caller validates the PCI device and maps
// BAR0 uncached through SDEISR (0xc4000 inclusive). All reads are 32-bit.
// SKL PRM vol. 2c, DDI_BUF_CTL, PWR_WELL_CTL, SHOTPLUG_CTL, SINTERRUPT
// and TRANS_DDI_FUNC_CTL. Linux i915_reg.h SDE_HOTPLUG_MASK_SPT gives
// the Sunrise Point bit assignments and TRANS_DDI_EDP_INPUT encodings.
#ifndef NATIVE_SKL_PORTS_H
#define NATIVE_SKL_PORTS_H
#include <stdint.h>

static inline uint32_t skl_port_read(volatile uint8_t *regs,unsigned offset){
    return *(volatile const uint32_t *)(regs+offset);
}

// Bits 0..4 reflect HPD pins A..E. Read the live south display interrupt
// status, never the sticky pulse flags, strap bits or interrupt identity.
// HPD requires firmware-enabled inputs. It reports the sink signal, not
// successful link training or the number of monitors behind an MST hub.
static unsigned skl_ports(volatile uint8_t *regs,int pipe_for_port[5]){
    if(!regs||((uintptr_t)regs&3)||!pipe_for_port)return UINT32_MAX;
    uint32_t isr=skl_port_read(regs,0xc4000);
    if(isr==UINT32_MAX)return UINT32_MAX;
    unsigned live=((isr>>24)&1)|((isr>>20)&14)|((isr>>21)&16);
    int route[5]={-1,-1,-1,-1,-1};
    if(live){
        // The HPD pins remain observable with either power well off.
        // Never request power or read registers in a gated domain.
        const unsigned pg1=1u<<28,pg2=1u<<30;
        uint32_t power=skl_port_read(regs,0x45404);
        if(power==UINT32_MAX||(power&(pg1|pg2))==pg2)return UINT32_MAX;
        for(unsigned t=0;t<4;t++){
            // Transcoders A/B/C use the same-numbered pipe and DDI B-E.
            // Transcoder eDP always uses DDI A and selects its input pipe.
            int edp=t==3;
            if(!(power&(edp?pg1:pg2))||!(live&(edp?1u:30u)))continue;
            unsigned offset=edp?0xf000:t*0x1000;
            uint32_t conf=skl_port_read(regs,0x70008+offset);
            if(conf==UINT32_MAX)return UINT32_MAX;
            if((conf>>30)!=3)continue; // requested and actually running
            uint32_t ddi=skl_port_read(regs,0x60400+offset);
            if(ddi==UINT32_MAX)return UINT32_MAX;
            if(!(ddi>>31))continue;
            unsigned port=edp?0:(ddi>>28)&7,mode=(ddi>>24)&7,pipe=t;
            if(edp){
                unsigned input=(ddi>>12)&7;
                if(mode!=2||(input&&input<4)||input>6)return UINT32_MAX;
                pipe=input&3;
                if(pipe&&!(power&pg2))return UINT32_MAX;
            }else if(!port||port>4||mode>3)return UINT32_MAX;
            // DP MST can assign several pipes to one pin. Keep the live
            // pin visible without pretending to know a unique route.
            if(!(live&(1u<<port))||mode==3)continue;
            uint32_t buf=skl_port_read(regs,0x64000+port*0x100);
            if(buf==UINT32_MAX||route[port]!=-1)return UINT32_MAX;
            if((buf>>31)&&!(buf&(1u<<7)))route[port]=(int)pipe;
        }
        uint32_t after=skl_port_read(regs,0x45404);
        if(after==UINT32_MAX||((power^after)&(pg1|pg2)))return UINT32_MAX;
    }
    for(unsigned p=0;p<5;p++)pipe_for_port[p]=route[p];
    return live;
}
#endif
