// Shared host lifecycle. Only the enabled controller types participate.
#ifdef BOARD_EHCI
#include "../ehci/ehci.h"
#endif
#ifdef BOARD_OHCI
#include "../ohci/ohci.h"
#endif
#ifdef USB_WORKSPACE
static int usb_storage_host(void){
#ifdef BOARD_EHCI
    if(ehci_count)return 1;
#endif
    return xhost_count!=0;
}
#endif
static void mouse_rates(UINT64 now){
#ifdef BOARD_OHCI
    ohci_rates(now);
#endif
    for(unsigned j=0;j<xhost_count;j++)for(unsigned i=0;i<xhosts[j].used;i++){
        XSlot *s=xhosts[j].slots_used[i];
        if(s&&!s->retiring)mouse_sample(s->mouse,now);
    }
}
static void ui_locks(unsigned locks){
    lock_leds=locks;
#ifdef BOARD_OHCI
    ohci_locks();
#endif
    for(unsigned j=0;j<xhost_count;j++){
        XHost *hc=xhosts+j;
        for(unsigned i=0;i<hc->used;i++)if(hc->slots_used[i])xled(hc->slots_used[i]);
    }
}
static void usb_repeats(UINT64 now){
    if(!repeat_due||tick_before(now,repeat_due))return;
    repeat_due=0;
#ifdef BOARD_OHCI
    ohci_repeat(now);
#endif
    for(unsigned i=0;i<xhost_count;i++){
        XHost *hc=xhosts+i;
        if(hc->state!=X_RUNNING)continue;
        for(unsigned j=0;j<hc->used;j++){
            XSlot *s=hc->slots_used[j];
            if(!s||s->retiring||!s->keyboard.due)continue;
            keyboard_tick(&s->keyboard,now,hz);
            repeat_hint(s->keyboard.due);
        }
    }
}
static __attribute__((noinline)) UINT64 usb_timed_window(UINT64 now,UINT64 delay){
    delay=remaining(now,delay,repeat_due);
    return usb_closing?delay:remaining(now,delay,usb_deadline());
}
// A checkpoint may borrow every ring except its caller's. Remember the
// skipped ring for the foreground without making the parked caller spin.
static inline UINT64 usb_window(UINT64 now,UINT64 delay,int reserve){
#ifdef BOARD_EHCI
    if(eh_pending)return 0;
#endif
#ifdef BOARD_OHCI
    if(ohci_pending)return 0;
#endif
    if((usb_more|(reserve?0:usb_deferred))||host_returns.first||(!reserve&&usb_seen!=usb_irqs))return 0;
    return (repeat_due|usb_next|usb_dirty)?usb_timed_window(now,delay):delay;
}
static void usb_service(void){
#ifdef BOARD_EHCI
    if(eh_pending)eh_service();
#endif
#ifdef BOARD_OHCI
    if(ohci_pending)ohci_service();
#endif
    unsigned backlog=usb_more|usb_deferred;
    if(backlog)usb_more=usb_deferred=0;
    usb_progress(NULL,backlog);
    if(host_returns.first)usb_dispatch(&host_returns);
    UINT64 due=usb_closing?0:usb_deadline();
    if(due){
        UINT64 now=ticks();
        XHost *hc=tick_before(now,due)?NULL:usb_ready_host(now);
        if(hc){
            if(!io_park)xtopology(hc);
            else if(task_start(&hc->task,hc,xtopology_run))usb_dirty=1;
            else xdeadline(hc,now+ticks_ms(50));
        }
    }
    if(repeat_due)usb_repeats(ticks());
}
static void usb_quiesce(void){
    usb_closing=1;
#ifdef BOARD_EHCI
    eh_stop();
#endif
#ifdef BOARD_OHCI
    ohci_stop();
#endif
    xquiesce();
}
