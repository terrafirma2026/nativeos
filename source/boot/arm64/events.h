// Preserve the complete GIC acknowledgement through EOI, including
// the GICv2 sender bits. Dispatch only the interrupt number.
void arm_irq(void){
    unsigned ack=gic_ack(),id=gic_id(ack);
    if(id>=1020)return;
    foreground_irqs++;
#ifdef ARM_IRQ_TRACE
    ARM_IRQ_TRACE(id);
#endif
    if(id==30){
        __asm__ volatile("msr cntp_ctl_el0,xzr; isb":::"memory");
        arm_timer_irq();
    }
    else if(hw.uart&&id==hw.uart_irq)uart_irq();
    else board_irq(id);
    gic_done(ack);
}
static volatile unsigned head,tail;
static uint8_t serial_input[128];
static inline void arm_serial(unsigned c){
    unsigned next=(tail+1)%sizeof serial_input;
    if(next!=head){serial_input[tail]=c;tail=next;}
}
// Recheck all wake sources with IRQs masked, then arm the physical timer once.
uint64_t arm_wait(void){
    if(!board_irq_ready())return 0;
    __asm__ volatile("msr daifset,#2":::"memory");
    if(head==tail&&!board_pending()){
        uint64_t deadline=board_deadline(arm_io_deadline(arm_ticks()));
        uint64_t before=arm_ticks();
        if(deadline>before){
            arm_alarm(deadline);
            unsigned seq=foreground_irqs;
            __asm__ volatile("msr daifclr,#2; isb":::"memory");
            while(foreground_irqs==seq)__asm__ volatile("yield":::"memory");
            return arm_ticks()-before;
        }
    }
    __asm__ volatile("msr daifclr,#2; isb":::"memory");
    return 0;
}
void arm_events(void){
    board_dispatch();
    for(unsigned i=0;head!=tail&&i<8;i++){
        unsigned c=serial_input[head];head=(head+1)%sizeof serial_input;
#ifdef ARM_SERIAL_STATUS
        if(c==20){ARM_SERIAL_STATUS();continue;}
#endif
        if(c>=1&&c<=8)arm_key(57+c,0);
        else if(c>='a'&&c<='z')arm_key(c-'a'+4,0);
        else if(c>='A'&&c<='Z')arm_key(c-'A'+4,2);
        else if(c>='0'&&c<='9')arm_key(c=='0'?39:c-'1'+30,0);
        else if(c==27||c==13||c==32||c==127||c==9)
            arm_key(c==27?41:c==13?40:c==32?44:c==127?42:43,0);
        else if(c==19)arm_key(22,1);
    }
}
