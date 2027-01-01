// QEMU virt with highmem=off, slot 1, INTA. Test-only PCI setup makes
// the emulated xHCI BAR available to the same MMIO controller driver.
static void virt_usb(void){
    uintptr_t cfg=0x3f008000;
    if((read32(cfg+8)>>8)!=0x0c0330)return;
    write32(cfg+16,0x10000000);
    write32(cfg+20,0);
    *(volatile uint16_t *)(cfg+4)=6;
}
static void virt_status(void){
    char state[]="CPU 0------- timer 0 usb 0\n";
    for(unsigned i=1;i<ARM_CPUS;i++){
        ArmStats s;
        if(!arm_worker_stats(i,&s))continue;
        state[4+i]=s.samples?'0'+i:'+';
        if(!s.samples&&!s.job)arm_work(i,JOB_BENCH);
    }
    state[19]=timer_seen?'1':'0';
    state[25]=usb_seen_irq?'1':'0';
    arm_log(state);
}
