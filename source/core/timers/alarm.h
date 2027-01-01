// The foreground and a direct IRQ share this CPU's one-shot alarm.
#ifndef NATIVE_ALARM_H
#define NATIVE_ALARM_H
static volatile uint64_t alarm_due,alarm_irq;
static int clock_armed(uint64_t when){
    uint64_t seq=clock_irqs;
    return when&&alarm_due==when&&alarm_irq==seq;
}
static void clock_disarm(void){
    uint64_t due=alarm_due;
    if(!due)return;
    alarm_due=0;
    // An expired TSC deadline clears itself. A stale interrupt alone
    // never proves that a more recent, future alarm was consumed.
    if(tsc_mode){
        if(alarm_irq==clock_irqs||tick_before(ticks(),due))clock_deadline(0);
    }
    else apic_write(0x380,0);
}
// Caller has checked that the deadline is in the future. Split an unsigned
// rollover at the last tick. A zero MSR value would disarm the timer.
static uint64_t clock_until(uint64_t now,uint64_t when){
    if(when<now)when=UINT64_MAX;
    uint64_t seq=clock_irqs;
    if(tsc_mode)clock_deadline(when);
    else apic_write(0x380,apic_count(when-now,hz,lapic_hz));
    // Publish the original generation last. If interrupted during the
    // write, the old generation forces a fresh check on the next turn.
    alarm_due=when;
    alarm_irq=seq;
    return when;
}
// A matching alarm only needs the ordered check at idle
// entry. A new alarm needs a current tick for expiry and APIC conversion.
static inline int clock_prepare_wait(uint64_t *when){
    if(timers.head&&tick_before(timers.head->due,*when))*when=timers.head->due;
    if(clock_armed(*when))return 1;
    uint64_t now=ticks();
    if(!tick_before(now,*when))return 0;
    *when=clock_until(now,*when);
    return 1;
}
static void timer_rearm(void){
    if(!clock_ready)return;
    if(!timers.head){clock_disarm();return;}
    uint64_t when=timers.head->due;
    if(clock_armed(when))return;
    // A stale probe can only request an extra interrupt. Dispatch checks
    // the due tick again and idle entry has its own ordered final check.
    uint64_t now=ticks();
    // Overdue work is already runnable. Leave any future alarm intact.
    if(tick_before(now,when))clock_until(now,when);
}
#endif
