// Boot-time results are immutable after the first speed acknowledgement.
static void simd_report(Report *r){
    SAY("Boot FIR | median ns per 1024 inputs | 5 batches of 8");ENDL();
    const char *names[]={"SSE2","AVX2","FMA"};
    for(unsigned i=0;i<cpu_topology.count;i++){
        SAY("Core ");DEC(i);SAY(" | ");
        const Simd *s=&boot_simd;
        if(i){
            if(!worker_online(i)){SAY("offline");ENDL();continue;}
            s=(const Simd *)((const UINT8 *)speed_pages[i-1]+JOB_SIMD);
        }
        DEC(s->bits);SAY("-bit | XCR0 ");HEX(s->xcr0,2);
        if(s->verified&SIMD_SSE2)SAY(" SSE2");
        if(s->verified&SIMD_AVX)SAY(" AVX");
        if(s->verified&SIMD_AVX2)SAY(" AVX2");
        if(s->verified&SIMD_AVX512)SAY(" AVX-512F");
        if(s->verified&SIMD_FMA)SAY(" FMA");
        if(s->enabled!=s->verified)SAY(" | verification mismatch");
        ENDL();
        if(!i||cpu_topology.count<=32)for(unsigned j=0;j<FIR_PATHS;j++)if(s->cycles[j]){
            SAY("  ");SAY(names[j]);SAY(" ");
            latency_ns(r,latency_ps(s->cycles[j],8,hz));
        }
        SAY(i?" | FIR ":" | fastest ");
        SAY((s->verified&SIMD_SSE2)&&s->selected<FIR_PATHS?names[s->selected]:"scalar");
        ENDL();
    }
    SAY("RAM copy | SSE2");
    if(boot_simd.verified&SIMD_AVX)SAY(" / AVX from 128 B");
    ENDL();
}
