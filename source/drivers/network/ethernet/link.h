// OS-less RTL8168H link setup. Volatile registers only.
#include "realtek_ocp.h"
static int phyop(unsigned reg,int write,unsigned val){
    if(chip!=RTL_XID || reg>31)return -1;
    R32(RTL_PHY_OCP)=rtl_ocp(RTL_MII+2*reg,write,val);
    RegisterCheck r={&R32(RTL_PHY_OCP),RTL_OCP_FLAG,write?0:RTL_OCP_FLAG,4,0};
    if(!register_match(&r,NULL,ticks_ms(1),ticks_us(10)))return -1;
    return r.value&65535;
}
static void relink(void){
    if(chip!=RTL_XID)return;
    int ctrl=phyop(0,0,0);
    if(ctrl<0 || (ctrl&0x8000))return;
    // IEEE 802.3 clause 22 MMD access: auto-negotiation, EEE advertisement.
    int adv=-1;
    if(phyop(13,1,7)>=0 && phyop(14,1,60)>=0 && phyop(13,1,0x4007)>=0)
        adv=phyop(14,0,0);
    if(adv>=0 && adv!=65535 && (adv&6))
        (void)phyop(14,1,adv&~6);
    phyop(13,1,0);
    if(phyop(0,1,(ctrl&~0x0c00)|0x1200)<0)return;
}
