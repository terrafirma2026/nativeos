// No formatting or rank selection on the measured path.
static void trace_report(Report *r,unsigned code){
    static const char *const names[]={
        "NVMe submit to CQ","NVMe submit to step","ICMP RX to TX","Mouse queue to present",
        "Counter pair","NVMe IRQ to CQ","NVMe IRQ to callback","Worker post to start",
        "Foreground lateness","Direct IRQ lateness"
    };
    _Static_assert(sizeof names/sizeof *names==TR_COUNT,"trace labels");
    if(code==79||code==80){
        if(code==80&&(!monitor_cpu.supported||!(monitor_cpu.power.c&1))){
            SAY("APERF unavailable. Use trace start.\r\n");return;
        }
        trace_start(code==80);
        __builtin_memset(pointer_stamps,0,sizeof pointer_stamps);
        for(unsigned i=0;i<32;i++){
            uint64_t start=trace_clock();
            trace_end(TR_COST,start);
        }
        SAY(capture.cycles?"APERF trace started":"TSC trace started");
        SAY(" | trace stop to finish\r\n");
        return;
    }
    if(code==81)trace_stop();
    SAY(capture.active?"Recording":"Stopped");
    SAY(" | first ");DEC(GAP_SAMPLES);SAY(" per path | unmatched NVMe IRQs ");
    DEC(capture.unpaired);SAY(" | invalid intervals ");DEC(capture.invalid);ENDL();
    SAY("Path | samples | unit | median | p99 | max\r\n");
    for(unsigned i=0;i<TR_COUNT;i++){
        Gaps *g=capture.path+i;
        if(!g->count)continue;
        uint64_t v[4];
        sample_stats(g,v);
        int cycles=capture.cycles&&i<=TR_COST;
        SAY(names[i]);SAY(" | ");DEC(v[0]);SAY(cycles?" | cycles":" | ns");
        for(unsigned j=1;j<=3;j++){
            SAY(" | ");DEC(cycles?v[j]:report_ns(v[j],hz));
        }
        ENDL();
    }
}
