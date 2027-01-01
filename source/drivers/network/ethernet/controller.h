#include "identity.h"
// The RTL8168H driver binds by PCI ID, revision, BAR type and XID.
static UINT32 nic_key;
#include "drivers/pci/config.h"
#include "dma.h"
// Extended MAC registers on the RTL8168H. No NVM or PHY writes.
static unsigned chip,method;
static int eri_ready(int reading){
    return io_register(&R32(0x74),4,1u<<31,(UINT32)reading<<31,ticks_ms(10),ticks_us(100));
}
static int eri_set(UINT32 at,UINT32 mask,UINT32 value){
    R32(0x70)=value;
    R32(0x74)=0x80000000u|(mask<<12)|at;
    return eri_ready(0);
}
static int setup_filter(void){
    if(chip!=RTL_XID)return 0;
    R32(0x74)=0xf0dc;
    if(!eri_ready(1))return 0;
    UINT32 filter=R32(0x70);
    if(filter==0xffffffff)return 0;
    // 8168H FIFO allocations and flow-control thresholds, then restart its packet filter.
    if(!eri_set(0xc8,15,(8u<<16)|2)||!eri_set(0xe8,15,(16u<<16)|6)||
       !eri_set(0xcc,3,0x38)||!eri_set(0xd0,3,0x48))return 0;
    if(!eri_set(0xdc,1,filter&0xfe))return 0;
    return eri_set(0xdc,1,(filter&255)|0x1d);
}
#include "link.h"
// This stack expects one data buffer per completed descriptor.
// Match the RTL8168H MAC initialization in r8168 and Linux r8169.
// Only the XID 541 receive aggregation control and counters are touched.
static UINT16 mac_read(UINT32 word){
    R32(RTL_MAC_OCP)=rtl_ocp(word,0,0);
    return (UINT16)R32(RTL_MAC_OCP);
}
static void mac_write(UINT32 word,UINT16 value){
    R32(RTL_MAC_OCP)=rtl_ocp(word,1,value);
    (void)R32(RTL_MAC_OCP);
}
static void one_frame_mode(void){
    if(chip!=RTL_XID)stop("Unexpected RTL8168 revision");
    UINT16 initial=mac_read(0xe63e);
    if(initial==0xffff)stop("Cannot read RTL8168H RX mode");
    UINT16 normal=initial&0xfff0u;
    mac_write(0xe63e,normal);
    mac_write(0xe63e,normal|1);
    mac_write(0xe63e,normal);
    mac_write(0xc094,0);
    mac_write(0xc09e,0);
    (void)mac_read(0xe63e);
}
#include "rtl8168h.h"
static __attribute__((cold)) UINT16 nic_prepare(void){
    if(pci_read(nic_key,0)!=RTL_ID||
       (pci_read(nic_key,8)&255)!=RTL_REV||(pci_read(nic_key,0x18)&~15u)!=bar||
       ((pci_read(nic_key,0x18)&4)&&pci_read(nic_key,0x1c)))stop("PCI identity or BAR changed at exit");
    UINT16 cmd=pci_read(nic_key,4);
    cmd=(cmd|0x402)&~4u;
    pci_write16(nic_key,4,cmd);
    if((pci_read(nic_key,4)&6)!=2)stop("PCI memory decode unavailable");
    for(int i=0;i<6;i++)mac[i]=R8(i);
    if((mac[0]&1)||!(mac[0]|mac[1]|mac[2]|mac[3]|mac[4]|mac[5]))stop("Invalid NIC MAC");
    chip=(R32(0x40)>>20)&0x7cf;
    if(chip!=RTL_XID)stop("Unexpected RTL8168 chip");
    UINT16 variant=mac_read(0xd006)>>8;
    method=variant==1?35:variant==3?36:30;
    shared_fifo();
    one_frame_mode();
    R8(0x6f)|=0xc0;
    relink();
    return cmd;
}
static unsigned link_mbps(void){
    if(virt.common)return !virt.failed&&(virt.config[6]&1)?1000:0;
    UINT8 link=R8(0x6c);
    return link==255||!(link&2)?0:link&16?1000:link&8?100:10;
}
#ifndef RTL_INTR_STATUS
#define RTL_INTR_STATUS() R16(0x3e)
#define RTL_INTR_ACK(bits) (R16(0x3e)=(bits))
#endif
enum { RTL_RX=0x03,RTL_RX_LINK=RTL_RX|0x20,RTL_TX=0x0c }; // IntrMask / IntrStatus
// Only acknowledge observed bits. Leave overflow accounting to the empty
// ring and never erase a link edge that wasn't present in this read.
static int link_status(UINT16 flags){
    if(flags==0xffff)return -1; // Inaccessible. Never trust a cached link.
    if(!flags)return 0;
    if(flags&RTL_TX)tx_reclaim();
    if(ring->r[rd].flags&OWN){
        if(flags&0x50)overflows++;
        RTL_INTR_ACK(flags);
    }else if(flags&0x20)RTL_INTR_ACK(0x20);
    return !!(flags&0x20);
}
static int link_changed(void){return virt.common?0:link_status(RTL_INTR_STATUS());}
// With bus mastering still off, require snooped PCIe traffic before using
// the Intel WB fast path. Only change Device Control, never its W1C status.
static int nic_snooped(void){
    if(!device_dma_ready()||!dma_region(ring,sizeof(*ring),1)||pci_read(nic_key,0)!=RTL_ID||
       chip!=RTL_XID||(pci_read(nic_key,4)&0x100004)!=0x100000)return 0;
    PciCaps c=pci_caps(nic_key);
    if(!c.complete||!c.express||c.express>0xf4)return 0;
    unsigned off=c.express+8;
    UINT16 ctl=pci_read(nic_key,off);
    if(ctl==0xffff)return 0;
    if(ctl&0x800)pci_write16(nic_key,off,ctl&~0x800u);
    return !(pci_read(nic_key,off)&0x800);
}
static int ether_events(void);
static __attribute__((cold)) int nic_enable(UINT16 cmd){
    ring_cancel();
    soft_reset();
    if(!ether_events())return 0;
    queue_setup();
    dma_coherent=nic_snooped();
    ring_init();
    pci_write16(nic_key,4,cmd|4);
    if(!(pci_read(nic_key,4)&4))stop("PCI bus master unavailable");
    R8(0x37)=12;
    R16(0x3e)=0xffff;
    if((R8(0x37)&12)!=12)stop("Realtek TX / RX disabled");
    return 1;
}
