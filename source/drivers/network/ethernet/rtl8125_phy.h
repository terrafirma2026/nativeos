// XID 641. Use the integrated PHY's OCP window, independent of which
// port owns the shared packet rings. See r8169_main and PHY Clause 22.
#include "realtek_ocp.h"

static int rtl_mac_field(uintptr_t b,unsigned reg,unsigned mask,unsigned bits){
    uintptr_t port=b+RTL_MAC_OCP;
    write32(port,rtl_ocp(reg,0,0));
    unsigned value=read32(port)&65535;
    if(value==65535)return 0;
    if((value&mask)==bits)return 1;
    write32(port,rtl_ocp(reg,1,(value&~mask)|bits));
    write32(port,rtl_ocp(reg,0,0));
    return (read32(port)&mask)==bits;
}
// Restore legacy INTA and queue 0 after every MAC reset, before link IRQs.
// No descriptor address is published until the format has been selected.
static int rtl_mac_start(uintptr_t b){
    volatile uint8_t *r=(volatile uint8_t *)b;
    if((r[0x37]&0x1c)||r[0x6f]==255)return 0;
    if(r[0xf2]&0x20){ // respect the board's PHY-disable input
        write32(b+RTL_MAC_OCP,rtl_ocp(0xdc04,0,0));
        unsigned pins=read32(b+RTL_MAC_OCP)&65535;
        if(pins==65535||!(pins&0x2000))return 0;
    }
    r[0x50]=0xc0;
    r[0x6f]|=0xc0; // retain PHY PLL
    r[0x34]=0;
    *(volatile uint16_t *)(b+0x7a)=0;
    for(unsigned i=0xa00;i<0xa80;i+=4)write32(b+i,0);
    int ok=rtl_mac_field(b,0xd40a,0x10,0)&& // leave ultra power saving
           rtl_mac_field(b,0xeb58,1,0)&&    // 16-byte TX descriptors
           rtl_mac_field(b,0xe614,0x700,0x200)&&
           rtl_mac_field(b,0xe63e,0xc30,0);
    if(ok)write32(b+0xf0,read32(b+0xf0)&~(1u<<19)); // RXDV gate
    r[0x50]=0;
    return ok;
}

enum { PHY_CONTROL=1, PHY_LAN, PHY_STATUS, PHY_FORCE, PHY_SLEEP, PHY_COPPER,
       PHY_GIGABIT, PHY_MULTIGIG, PHY_RESTART, PHY_CONFIRM };
static int rtl_phy_op(RtlPort *p,unsigned phase,int write,unsigned value){
    static const uint16_t reg[]={
        0,RTL_MII,0xa420,RTL_MII+2,0xa5b4,0xa430,RTL_MII+8,RTL_MII+18,0xa5d4,RTL_MII,RTL_MII
    };
    p->phase=phase;
    p->writing=write;
    write32(p->base+RTL_PHY_OCP,rtl_ocp(reg[phase],write,value));
    // OCP has a completion bit but no completion IRQ. Sample once at
    // 250 us. Allow the PHY its full 100 ms wake interval before LAN_ON.
    uint64_t delay=write&&phase==PHY_CONTROL?(hz+9)/10:(hz+3999)/4000;
    p->due=channel_deadline(arm_ticks(),delay);
    return 0;
}
// A foreground turn finishes at most one OCP operation per port. After
// AN restart, only LinkChg wakes the port, including when no cable is fitted.
static int rtl_start_port(RtlPort *p){
    if(!p->phase){
        if(!rtl_mac_start(p->base))return -1;
        if(p->prepared||rtl_speed(p))return 1;
        return rtl_phy_op(p,PHY_CONTROL,0,0);
    }
    unsigned reply=read32(p->base+RTL_PHY_OCP);
    if(reply==UINT32_MAX||(reply>>31)==p->writing)return -1;
    if(!p->writing){
        unsigned v=reply&65535,next=v;
        if(v==65535)return -1;
        switch(p->phase){
        case PHY_CONTROL:
            if(v&0xc000)return -1; // reset or diagnostic loopback
            p->control=(v&~0x0e00)|0x1000; // wake and enable negotiation
            return rtl_phy_op(p,PHY_CONTROL,1,p->control);
        case PHY_LAN:
            if((v&7)!=3)return -1;
            break;
        case PHY_STATUS:
            if(!(v&8)||!(v&0x7800))return -1;
            p->advertise=((v>>6)&0x1e0)|1; // supported 10/100 modes
            break;
        case PHY_FORCE: next=v&~0x8000;break; // release forced speed
        case PHY_SLEEP: next=v&~4u;break; // disable auto link-down power save
        case PHY_COPPER: next=(v&~0xfffu)|p->advertise;break;
        case PHY_GIGABIT: next=(v&~0x1300u)|0x200;break; // 1000BASE-T full duplex
        case PHY_MULTIGIG: next=v|0x80;break; // 2500BASE-T full duplex
        case PHY_CONFIRM: return (v&0xdc00)==0x1000?1:-1;
        default:return -1;
        }
        if(next!=v)return rtl_phy_op(p,p->phase,1,next);
    }
    if(p->phase==PHY_MULTIGIG)return rtl_phy_op(p,PHY_RESTART,1,p->control|0x200);
    return rtl_phy_op(p,p->phase+1,0,0);
}
