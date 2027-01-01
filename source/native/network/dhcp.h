static inline UINT32 lease_id(UINT64 now){return (UINT32)now;}
#include "lease.h"
// The PHY can settle while the engine services the desktop. Neither
// the disconnected case nor a late DHCP reply owns a private idle loop.
typedef struct { UINT64 settled; UINT16 command; int starting; } WiredService;
static void wired_start(WiredService *s){
    if(!nic_key){ui_network(NET_ABSENT,0);return;}
    if(!virt.common){
        s->command=nic_prepare();
        s->settled=ticks()+ticks_ms(750);
        s->starting=1;
    }
    quiet_irq=ether_irqs-1;
    forget_lease();
}
static UINT64 wired_step(WiredService *s){
    if(!nic_key)return 0;
    if(s->starting){
        // Arm the link vector even with the cable out.
        if(tick_before(ticks(),s->settled))return s->settled;
        s->starting=0;
        if(!nic_enable(s->command)){
            nic_key=0;
            ui_network(NET_ABSENT,0);
            return 0;
        }
    }
    if(wired.phase==NET_ONLINE){
        online_service();
        if(session_ended){
            online_end();
            quiet_irq=ether_irqs-1;
            forget_lease();ui_network(NET_LINK,0);
            return ticks();
        }
        return lease_due;
    }
    UINT64 seq=ether_irqs;
    if(quiet_irq==seq&&!ether_ready()&&(!wired.deadline||tick_before(ticks(),wired.deadline)))
        return wired.deadline;
    quiet_irq=seq;
    int changed=link_changed();
    unsigned speed=link_mbps();
    if(!speed||changed)forget_lease();
    UINT8 *packet;
    UINTN n=receive(&packet);
    if(speed)dhcp_step(ticks(),packet,n);
    if(n)release_rx();
    if(wired.phase==NET_ONLINE){
        acks++;
        session_ended=0;
        lease_due=renewal_tick(ticks(),wired.lease);
        ui_network(NET_ONLINE,speed);
#ifdef NATIVE_MULTIBOOT
        mb_log("Ethernet online\n");
#endif
        return ticks();
    }
    ui_network(wired.phase,speed);
    return n?ticks():wired.deadline;
}
