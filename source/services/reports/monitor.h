// Use the same bounded output as the device reports. A pending measurement
// retains its counters in the calling future. No pointers escape this call.
extern uint32_t lab_irqs(uint64_t *);
static void report_mhz(Report *r,uint64_t value){
    if(value){DEC(value);SAY(" MHz");}
    else SAY("unavailable");
}
static uint64_t report_ns(uint64_t ticks,uint64_t rate){
    // Split whole seconds first. The calibrated TSC is at most 20 GHz.
    uint64_t scale=rate>10000000000ULL?2:1,unit=1000000000/scale;
    rate=(rate+scale/2)/scale;
    return (ticks/rate)*unit+(ticks%rate*unit+rate/2)/rate;
}
static void report_interval(Report *r,uint64_t ticks,uint64_t rate){
    DEC(ticks);SAY(" ticks (");DEC(report_ns(ticks,rate));SAY(" ns)");
}
static void report_irq(Report *r){
    static const char *const cause[]={"none","load chart","status refresh","I/O test","other"};
    uint64_t v[15+CPU_LIMIT]={0};
    unsigned late=lab_irqs(v);
    SAY("TSC ");DEC(v[1]);SAY(" Hz | one-shot timers ");
    SAY(v[0]==2?"TSC deadline":v[0]==1?"APIC countdown":"unavailable");ENDL();
    SAY("Timer IRQs");
    for(unsigned i=0;i<lab_cpu_count();i++){SAY(" | core ");DEC(i);SAY(" ");DEC(v[15+i]);}
    ENDL();SAY(virt.common?"VirtIO net MSI-X":v[4]?"RTL8168H MSI":"RTL8168H polling");SAY(" | network IRQs ");DEC(v[2]);
    SAY(" | other ");DEC(v[3]);ENDL();
    SAY("xHCI USB IRQs ");DEC(v[8]);SAY(" | worker reply IRQs ");DEC(v[14]);ENDL();
    if(v[1]){
        SAY("Timer callbacks ");DEC(v[11]);SAY(" | late last ");report_interval(r,v[12],v[1]);
        SAY(" | max ");report_interval(r,v[13],v[1]);SAY(" | max callback ");SAY(cause[late<4?late:4]);ENDL();
    }
    SAY("Core 0 foreground IRQs ");SAY(v[9]?"enabled":"disabled");
    SAY(" | device and worker interrupts while active ");DEC(v[10]);ENDL();
    SAY("Core 0 always awake | IRQ waits ");DEC(v[5]);SAY(" | idle ");DEC(v[6]);
    SAY(" ms | fallback waits ");DEC(v[7]);ENDL();
}
static void report_status(Report *r,int net){
    if(net){SAY(virt.common?"VirtIO net | ":"RTL8168H | ");DEC(link_mbps());SAY(" Mbps | DHCP ");}
    else{
        SAY("NativeOS " NATIVE_VERSION " | UEFI boot services exited\r\n");
        SAY("Console on boot processor | initial APIC ID ");DEC(cpu_leaf(1,0).b>>24);
        SAY(" | uptime ");DEC(lab_time()/1000);SAY(" s\r\nFramebuffer ");
        DEC(screen.width);SAY("x");DEC(screen.height);SAY(" | Ethernet ");
    }
    for(int shift=24;shift>=0;shift-=8){if(shift<24)SAY(".");DEC(wired.addr>>shift&255);}
    if(net){
        SAY(" | ACKs ");DEC(acks);SAY("\r\nRX ");DEC(frames);SAY(" | TX ");DEC(sent);
        SAY(" | Bad ");DEC(dropped);SAY(" | Overrun ");DEC(overflows);SAY(" | Ping replies ");DEC(icmp_out);
        SAY("\r\nDMA ");SAY(dma_coherent?"coherent":"explicit sync");SAY(" | RX/TX swaps ");DEC(swaps);
        SAY(" | lines flushed ");DEC(flush_lines);SAY(" | TX busy ");DEC(tx_busy);
    }else{SAY("\r\nDesktop | core 0 active clock ");report_mhz(r,panel.mhz);}
    ENDL();
}
static void report_cpu(Report *r,const uint64_t *v,char name[49]){
    static const char *const turbo[]={"setup skipped","already enabled","enabled at boot, verified","verification failed"};
    unsigned end=48;
    while(end&&(!name[end-1]||name[end-1]==' '))name[--end]=0;
    while(end&&(!*name||*name==' ')){name++;end--;}
    SAY(end?name:"x86-64");SAY(" | CPUID ");HEX(v[0],8);ENDL();
    if(v[9]){
        SAY("Turbo Boost ");SAY(v[10]?"enabled":"disabled or unavailable");SAY(" | ");
        SAY(turbo[v[9]<4?v[9]:0]);ENDL();
    }
    unsigned ratio=(v[11]>>8)&255;
    switch(v[11]&255){
    case 1:SAY("Hardware-managed P-states active\r\n");break;
    case 2:SAY("SpeedStep inactive\r\n");break;
    case 3:SAY("Turbo ratio ");DEC(ratio);SAY("x | request skipped\r\n");break;
    case 4:
        SAY("SpeedStep at boot ");DEC(ratio);SAY("x | requested 31x | readback ");DEC(v[11]>>16&255);
        SAY("x (");SAY(v[11]>>24==1?"verified":"mismatch");SAY(")\r\n");break;
    }
    if(v[2]){DEC(v[2]);SAY(" cores / ");DEC(v[3]);SAY(" threads detected | ");DEC(v[12]);SAY(" online\r\n");}
    SAY("Console on boot processor | APIC ID ");DEC(v[1]);ENDL();
    SAY("CPUID base ");report_mhz(r,v[4]);SAY(" | max ");report_mhz(r,v[5]);
    SAY(" | Desktop active average ");report_mhz(r,v[8]);ENDL();
    SAY("TSC ~");DEC(v[6]);SAY(" Hz | invariant ");SAY(v[7]?"yes":"unreported");ENDL();
}
static void report_temperature(Report *r,const uint64_t *v){
    SAY("TjMax ");DEC(v[0]);SAY(" C");ENDL();
    for(unsigned i=1;i<=2;i++){
        unsigned margin=v[i]>>16&127;
        SAY(i==1?"Boot core ":"Package ");
        if(!(v[i]&(1u<<31))||margin>v[0])SAY("unavailable");
        else{
            DEC(v[0]-margin);SAY(" C | ");DEC(margin);SAY(" C to TjMax | thermal status ");
            SAY(v[i]&1?"active":"clear");
        }
        ENDL();
    }
}
static void report_limits(Report *r,const uint64_t *v,unsigned samples){
    SAY("Live limits | ");DEC(samples);SAY("/100 samples over ");DEC(v[12]);SAY(" us | desktop active average ");
    report_mhz(r,v[10]);SAY(" | non-turbo ratio ");DEC(v[11]);SAY("x\r\n");
    SAY("External PROCHOT limit ");DEC(v[0]);SAY(" | external PROCHOT/FORCEPR input ");DEC(v[1]);
    SAY(" | CPU thermal limit ");DEC(v[2]);SAY("\r\nPL1 ");DEC(v[3]);SAY(" | PL2 ");DEC(v[4]);
    SAY(" | VR thermal ");DEC(v[5]);SAY(" | VR current ");DEC(v[6]);ENDL();
    SAY("Live reasons OR 0x");HEX(v[7],4);SAY(" | sticky log 0x");HEX(v[8],4);
    SAY(" | core status 0x");HEX(v[9],4);ENDL();
}
static void report_distribution(Report *r,const uint64_t *stats,uint64_t rate){
    SAY("Median ");report_interval(r,stats[0],rate);SAY(" | p99 ");report_interval(r,stats[1],rate);
    SAY(" | max ");report_interval(r,stats[2],rate);ENDL();
}
static void report_timing(Report *r,const uint64_t *v,unsigned mode){
    if(mode==4||mode==8||mode==10){
        if(mode==8||mode==10){
            SAY("Callbacks ");DEC(v[1]);SAY(" | paired ");DEC(v[2]);SAY(mode==10?" | foreground ":" | direct ");DEC(v[6]);
            SAY(" | early ");DEC(v[7]);SAY(" | unstamped ");DEC(v[8]);SAY(" | missed periods ");DEC(v[11]);ENDL();
            SAY("Deadline to callback | ");DEC(v[13]);SAY(" samples | ");report_distribution(r,v+14,v[0]);
        }
        if(!v[2]){SAY("No matching timer IRQ timestamps.\r\n");return;}
        SAY(mode==10?"Core 0 | timer IRQ to direct callback | ":mode==8?"Core 0 | timer IRQ to callback while awake | ":"Core 0 | timer IRQ to foreground while awake | ");DEC(v[2]);SAY(" samples in ");DEC(v[12]);SAY(" us\r\n");
        report_distribution(r,v+3,v[0]);
    }else{
        uint64_t us=report_ns(v[1],v[0])/1000;
        SAY("Boot core | ");DEC(v[2]);SAY(" live timer samples in ");DEC(us/1000);SAY(".");
        rnumber(r,us%1000,10,3);SAY(" ms | ");DEC(v[11]);SAY(" missed periods\r\n");
        SAY("Deadline lateness at 100 us cadence | median ");DEC(report_ns(v[3],v[0]));
        SAY(" ns | p99 ");DEC(report_ns(v[4],v[0]));SAY(" ns\r\n");
        SAY("Max ");DEC(report_ns(v[5],v[0]));SAY(" ns (");DEC(v[5]);SAY(" TSC ticks) | >=1 us ");DEC(v[6]);
        SAY(" | >=10 us ");DEC(v[7]);SAY(" | >=100 us ");DEC(v[8]);ENDL();
    }
    if(v[9]){SAY("SMIs during sample ");DEC(v[10]);ENDL();}
    else if(mode==2)SAY("SMI counter unavailable\r\n");
}
// Modes 0..4 and 8 follow the processor sampler. Instant read-only queries do
// not use the command timer and may run while a primary sample is pending.
int lab_monitor(unsigned mode,int first,uint64_t v[17],unsigned char *dst,unsigned cap){
    Report out={dst,0,cap},*r=&out;
    if(mode==5)report_irq(r);
    else if(mode==6||mode==7)report_status(r,mode==7);
    else{
        char brand[49]={0};
        int n=mode<2?lab_telemetry(mode,v,(uint8_t *)brand):lab_sample(mode,v,first);
        if(n<0)return 0;
        if(!n){SAY("Measurement unavailable on this CPU.\r\n");return -(int)r->n;}
        if(mode==0)report_cpu(r,v,brand);
        else if(mode==1)report_temperature(r,v);
        else if(mode==3)report_limits(r,v,n);
        else report_timing(r,v,mode);
    }
    return r->n;
}
uint32_t lab_freq_parse(const unsigned char *s,uintptr_t n){
    return n>4?UINT32_MAX:frequency_parse((const char *)s,n,frequency_limit());
}
int lab_clock_reply(unsigned request,uint32_t state[4],uint64_t *until,unsigned char *dst,unsigned cap){
    Report out={dst,0,cap},*r=&out;
    if(!*until&&!lab_frequency(request,state)){
        if(request){SAY("Frequency control unavailable or readback failed.\r\n");return -(int)r->n;}
        SAY("Active clock ");report_mhz(r,panel.mhz);SAY(" | target unavailable\r\n");return r->n;
    }
    if(request&&state[2]!=lab_cpu_count()){
        int n=lab_speed_ack(state,until);
        if(n==2)return 0;
        if(n!=1){SAY("Target ");DEC(state[0]);SAY(state[1]?" MHz | only ":"% | only ");DEC(state[2]);SAY("/");DEC(lab_cpu_count());SAY(" cores confirmed\r\n");return -(int)r->n;}
    }
    if(!state[1]){
        SAY(state[3]==PERF_AMD?"AMD CPPC":"Intel HWP");
        if(state[0]){SAY(" | requested ");DEC(state[0]);SAY("% | confirmed ");DEC(state[2]);SAY("/");DEC(lab_cpu_count());}
        else SAY(" | firmware default");
        SAY(" | active clock ");report_mhz(r,panel.mhz);ENDL();
        return r->n;
    }
    SAY("Target ");DEC(state[0]);SAY(" MHz | latest desktop sample ");report_mhz(r,monitor_mhz);ENDL();
    SAY("Shared target confirmed on ");DEC(state[2]);SAY("/");DEC(lab_cpu_count());SAY(" cores\r\n");
    if(state[3]){
        SAY("Speed Shift | low ");DEC(state[3]>>24);SAY(" | efficient ");DEC(state[3]>>16&255);
        SAY(" | high ");DEC(state[3]&255);ENDL();
    }else SAY("SpeedStep | Turbo chooses the effective clock\r\n");
    SAY("Turbo ratios for 1/2/3/4 active cores: ");
    for(unsigned i=0;i<4;i++){if(i)SAY(" / ");DEC(state[1]>>(8*i)&255);SAY("x");}
    ENDL();return r->n;
}

// Like the clock report, return zero while the worker owns a request.
// Render only a complete snapshot, so retries never duplicate a prefix.
int lab_core_reply(unsigned id,unsigned op,int brief,uint64_t *ticket,unsigned char *dst,unsigned cap){
    Report out={dst,0,cap},*r=&out;
    uint64_t v[9]={0};
    int rc=lab_core(id,op,v,ticket);
    if(rc==2)return 0;
    SAY("Core ");DEC(id);SAY(" | ");
    if(rc!=1){
        SAY(rc==-1?"busy, stop the current job first":rc==-2?"command timed out, check status":"unavailable");
        ENDL();return -(int)r->n;
    }
    SAY("APIC ");DEC(v[1]);SAY(" | ");
#ifdef NATIVE_INT8
    if(v[2]==JOB_INT8)SAY("INT8");
    else
#endif
    SAY(!id?"console":v[2]==1?"xorshift":v[2]==2?"FIR filter":v[2]==3?"benchmark":"idle");
    SAY(" | ");DEC(v[0]);SAY("% load\r\n");
    if(!brief&&v[3]&&v[8]){
        uint64_t ms=(__uint128_t)v[5]*1000/v[8],ns=(__uint128_t)v[6]*1000000000/v[8];
        SAY(v[3]==1?"  Xorshift":v[3]==2?"  FIR":"  Benchmark");
        SAY(" | ");DEC(v[4]);SAY(" samples | ");DEC(ms);SAY(" ms");
        if(ms){SAY(" | ");DEC((__uint128_t)v[4]*1000/ms);SAY(" samples/s");}
        SAY(" | longest 1024-sample block ");DEC(ns);SAY(" ns | result ");HEX(v[7],8);ENDL();
    }
    if(op==3){SAY("  Runs for 1 second. Read with core ");DEC(id);SAY(" status.\r\n");}
    return r->n;
}
