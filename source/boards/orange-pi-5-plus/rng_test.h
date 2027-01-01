static void check_rng(const void *dt){
    unsigned count=arm_count;
    uint64_t start=now;
    hw.psci=1;rng_start();assert(!hw.rng);
    random_reads=random_writes=random_route=random_data=0;
    memset(random_regs,0,sizeof random_regs);
    scmi[1]=1;scmi_fault=12;
    rk_rng_attach(dt);
    assert(!random_reads&&!trng.base&&!entropy_batch.request);
    arm_count=count;scmi_fault=0;
    rk_rng_attach(dt);assert(!trng.base&&random_reads==1); // bad revision
    random_regs[60]=0x46bc;
    unsigned bad[]={0,0x40000200,0x80000200,0x200};
    for(unsigned i=0;i<4;i++){
        arm_count=count;random_regs[1]=bad[i];random_regs[4]=i==3;
        rk_rng_attach(dt);
        assert(!trng.base&&!random_writes&&!random_route);
    }
    arm_count=count;random_regs[4]=0;route_fail=1;
    rk_rng_attach(dt);assert(!trng.base&&!random_route);
    arm_count=count;route_fail=0;
    rk_rng_attach(dt);rk_rng_attach(dt);
    assert(arm_count==count+1&&arm_device[count].driver&&random_route&&!random_writes);
    assert(!rk_rng_irq(431)&&entropy_batch.request&&entropy_batch.cancel);
    unsigned out[8]={0};
    random_stuck=random_regs[5]=1;
    assert(entropy_batch.request(out,now)==UINT64_MAX&&!random_regs[0]);
    random_stuck=0;
    for(unsigned mode=0;mode<6;mode++){
        random_regs[5]=1; // stale power-on data
        uint64_t due=entropy_batch.request(out,now);
        assert(due==now+10&&random_regs[0]==1&&random_regs[2]==8&&random_regs[24]==1000);
        assert(random_regs[4]==0x80000001&&!random_regs[5]);
        assert(rk_rng_irq(432)&&!entropy_batch.event);
        unsigned reads=random_reads,before=random_data;
        assert(entropy_batch.request(out,now+1)==due&&random_reads==reads);
        if(mode==1){entropy_batch.cancel();assert(!channel_busy(&trng.channel));}
        if(mode==2||mode==3)now=due;
        if(mode!=2){
            for(unsigned i=0;i<8;i++)random_regs[8+i]=mode==4?17:i+32;
            random_regs[5]=1;
            if(mode==5)random_regs[5]|=4;
            assert(rk_rng_irq(432)&&random_data==before);
        }
        if(mode==0){
            assert(entropy_batch.event==1&&!entropy_batch.request(out,now));
            for(unsigned i=0;i<8;i++)assert(out[i]==i+32);
        }else if(mode!=1){
            assert(entropy_batch.request(out,now)==UINT64_MAX);
            for(unsigned i=0;i<8;i++)assert(!out[i]);
        }
        assert(random_data==before+(mode==0||mode==4?8:0));
        assert(!entropy_batch.event&&!random_regs[0]&&!random_regs[4]&&!channel_busy(&trng.channel));
    }
    // Exercise the shared ARM provider directly, including an interrupted
    // request and a delayed foreground turn after a timely interrupt.
    random_regs[5]=0;
    assert(entropy_collect(now,hz)==now+10);
    entropy_clear();
    assert(!channel_busy(&trng.channel)&&!entropy_batch.event);
    assert(entropy_collect(now,hz)==now+10);
    random_regs[5]=1;
    assert(rk_rng_irq(432)&&entropy_batch.event==1);
    now+=20;
    assert(rk_rng_irq(432)&&!entropy_collect(now,hz));
    for(unsigned i=0;i<8;i++)assert(entropy_seed.words[i]==i+32);
    entropy_clear();
    assert(entropy_collect(now,hz)==now+10);
    now+=10;
    assert(entropy_collect(now,hz)==UINT64_MAX&&!channel_busy(&trng.channel));
    memset(&trng,0,sizeof trng);
    memset(&entropy_batch,0,sizeof entropy_batch);
    arm_count=count;now=start;
    puts("PASS TRNGv1 clock, revision, seed state, stale data, IRQ, cancel, timeout and failed output");
}
