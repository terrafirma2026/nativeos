// A single wired adapter owns both DMA queues. Packet and protocol
// processing stay on the boot CPU. The ISR records work even during rendering.
#ifndef LAB_EVENTS_H
#define LAB_EVENTS_H
static unsigned msi_live,tx_blocked;
static UINT64 quiet_until,quiet_irq,phy_due;
#include "virtio.h"
#include "select.h"
static void ether_bind(void){
    Device *d=pci_network();
    if(d&&dma_access(d->key,ring,sizeof *ring)){
        nic_key=d->key;
        bar=(UINT32)pci_base(d,2);
        return;
    }
    for(unsigned i=0;i<device_count&&!nic_key;i++)
        if(vnet_candidate(devices[i].id))vnet_open(devices+i);
}
static int ether_irq_stop(void){
    if(virt.common)return vnet_stop();
    if(!msi_live)return 1;
    if(pci_read(nic_key,0)!=RTL_ID)return 0;
    R16(0x3c)=0;
    return irq_stop(pci_device(nic_key),&msi_live,NULL);
}
static void ether_events(void){
    if(!clock_ready||pci_read(nic_key,0)!=RTL_ID||!(pci_read(nic_key,4)&(1u<<20)))return;
    Device *d=pci_device(nic_key);
    if(!d||!d->msi)return;
    R16(0x3c)=0;
    if(device_irq_start(d,VECTOR_ETHER,0,&msi_live)){
        // RX OK, RX error and link change stay enabled while core 0 works.
        // link_changed() acknowledges the device status before receive().
        R16(0x3c)=RTL_RX_LINK;
        if((R16(0x3c)&RTL_RX_LINK)!=RTL_RX_LINK&&!ether_irq_stop())stop("Ethernet IRQ shutdown unconfirmed");
    }else if(msi_live)stop("Ethernet IRQ setup unconfirmed");
}
// Reserve TX credit for immediate TCP replies. Enable TxOK / TxErr
// only when it cannot claim that token. Do not consume or recycle the RX.
static void tx_resume(void){
    if(msi_live&&!virt.common){R16(0x3c)=RTL_RX_LINK;RTL_INTR_ACK(RTL_TX);}
    tx_blocked=0;
}
static inline int tx_credit(void){
    if(virt.common){
        vnet_reclaim();
        tx_blocked=!!(ring->t[wr].flags&OWN);
        return !tx_blocked;
    }
    if(ring->t[wr].flags&OWN){
        quiet_until=0;
        if(msi_live){
            RTL_INTR_ACK(RTL_TX);
            if(!tx_blocked)R16(0x3c)=RTL_RX_LINK|RTL_TX;
            (void)R16(0x3c);
        }
        tx_blocked=1;
        // Completion could precede interrupt enable. Recheck after the flush.
        if(ring->t[wr].flags&OWN)return 0;
    }
    if(tx_blocked)tx_resume();
    return 1;
}
// IntrStatus carries the link edge. A PHY speed read on every packet
// would force a second PCIe round trip. Validate the level periodically
// even on a busy link, and at every check when MSI is unavailable.
static inline int ether_online(UINT64 now){
    if(virt.common)return link_mbps()!=0;
    if(msi_live&&phy_due&&tick_before(now,phy_due)){
        // The last ready descriptor proves RX work. Acknowledge RX only,
        // then flush that posted write with the required link status read.
        // Delay and the next receive both recheck DMA and the IRQ count.
        if(!tx_blocked&&!(ring->r[rd].flags&OWN)&&
           (ring->r[(rd+1)%NR].flags&OWN)&&!(ring->t[wr].flags&OWN)){
            UINT64 irq=ether_irqs;
            RTL_INTR_ACK(RTL_RX);
            UINT16 status=RTL_INTR_STATUS();
            if(!(status&~RTL_TX)&&irq==ether_irqs){
                quiet_irq=irq;
                quiet_until=tick_before(phy_due,lease_due)?phy_due:lease_due;
            }
            return !link_status(status);
        }
        return !link_changed();
    }
    if(link_changed()||!link_mbps())return 0;
    phy_due=now+ticks_ms(100);
    return 1;
}
// Reuse a confirmed empty ring on unrelated timer wakes only. Always
// check both DMA cursors, including the first turn that could block TX.
static inline int ether_quiet(UINT64 now){
    if(msi_live&&!tx_blocked&&tick_before(now,quiet_until)&&
       (ring->r[rd].flags&OWN)&&!(ring->t[wr].flags&OWN)&&ether_irqs==quiet_irq)return 1;
    quiet_until=0;
    return 0;
}
static inline int ether_ready(void){
    if(tx_blocked)return !(ring->t[wr].flags&OWN);
    return virt.common?!virt.failed&&vq_ready(&virt.rx):!(ring->r[rd].flags&OWN);
}
// A queued descriptor is runnable only when its reply slot is free.
// Bound missed TX interrupts by the same recovery interval as polling RX.
static UINT64 ether_delay(UINT64 start,UINT64 delay){
    if(virt.common){
        if(vq_ready(&virt.tx))vnet_reclaim();
        return ether_ready()?0:delay;
    }
    if(tx_blocked){
        if(!(ring->t[wr].flags&OWN))return 0;
        return delay>ticks_us(100)?ticks_us(100):delay;
    }
    if(!(ring->r[rd].flags&OWN))return 0;
    if(!msi_live)return delay>ticks_us(100)?ticks_us(100):delay;
    if(quiet_until)return ether_irqs==quiet_irq?remaining(start,delay,quiet_until):0;
    // Take the counter before the final IntrStatus read. The device latch
    // covers an MSI arriving between the recheck and the active wait.
    UINT64 irq=ether_irqs;
    UINT16 status=RTL_INTR_STATUS();
    // An inaccessible device reads back all ones, never a runnable packet.
    if(status==0xffff)return delay>ticks_ms(100)?ticks_ms(100):delay;
    if(status&RTL_TX)tx_reclaim();
    if((status&(RTL_RX_LINK|0x50))||!(ring->r[rd].flags&OWN)||irq!=ether_irqs)return 0;
    if(!lease_due||session_ended||(status&~RTL_TX))return delay;
    // Bound a lost link interrupt. Timer wakes must not slide this deadline.
    UINT64 cap=remaining(start,ticks_ms(100),lease_due);
    cap=remaining(start,cap,phy_due);
    if(!cap)return 0;
    quiet_irq=irq;
    quiet_until=start+cap;
    return delay<cap?delay:cap;
}
#endif
