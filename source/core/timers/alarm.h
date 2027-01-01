// Only the foreground writes the local timer. An IRQ invalidates the
// cached alarm, including an early or saturated APIC countdown.
#ifndef NATIVE_ALARM_H
#define NATIVE_ALARM_H
static uint64_t alarm_due,alarm_irq;
static int clock_armed(uint64_t when){
    return when&&alarm_due==when&&alarm_irq==clock_irqs;
}
static void clock_disarm(void){
    if(!alarm_due)return;
    alarm_due=0;
    if(tsc_mode)clock_deadline(0);
    else apic_write(0x380,0);
}
// Caller has checked that the deadline is in the future. Split an unsigned
// rollover at the last tick. A zero MSR value would disarm the timer.
static uint64_t clock_until(uint64_t now,uint64_t when){
    if(when<now)when=UINT64_MAX;
    alarm_irq=clock_irqs;
    alarm_due=when;
    if(tsc_mode)clock_deadline(when);
    else apic_write(0x380,apic_count(when-now,hz,lapic_hz));
    return when;
}
// IRQs are masked. A matching alarm only needs the ordered check at idle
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
