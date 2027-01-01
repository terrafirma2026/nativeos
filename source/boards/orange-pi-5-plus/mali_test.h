// Interrupt-level register model, independent of GPU driver constants.
static void mc_irq(unsigned flags,unsigned ready){
    assert(mc_route&&mali.due);
    mc[8]|=flags;
    mc[0x160/4]=ready;
    assert(!mali_irq(124)&&!mali_irq(125)&&mali_irq(126));
    assert(!mc[10]&&!mc[8]&&mali.event);
    mali_service();
}
static void mc_stage(unsigned stage){
    memset(mc,0,sizeof mc);
    mc[0]=0xa8670005;mc[0x14/4]=0x2830;mc[0x18/4]=0xff;
    mc[0x100/4]=0x33;mc[0x120/4]=1;
    mali.phase=0;mali.event=0;mali.due=0;mali.result=NULL;
    if(!stage)return;
    assert(!strcmp(mali_cache_start(&mali),"in progress"));
    assert(mc[0x304/4]==31&&mc[10]==0x403&&mc[0x1a0/4]==1&&!mc[0x30/4]);
    if(stage==1)return;
    mc_irq(0x600,1);
    assert(mc[10]==0x20003&&mc[0x30/4]==0x304&&!mc[0x1e0/4]);
    if(stage==2)return;
    mc_irq(0x20000,1);
    assert(mc[10]==0x403&&mc[0x1e0/4]==1);
}
static void check_mali(void *dt){
    uint64_t start=now;
    unsigned count=arm_count;
    mali=(MaliCsf){0};mc_reads=mc_writes=0;
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-mali");
    fdt32_t *clock=fdt_getprop_w(dt,n,"clocks",NULL);
    assert(clock);
    fdt32_t save=clock[5];clock[5]=clock[1];
    mali_discover(dt);
    assert(arm_count==count+1&&!mali.base&&!arm_device[count].driver);
    arm_count=count;clock[5]=save;
    fdt32_t *lines=fdt_getprop_w(dt,n,"interrupts",NULL);
    assert(lines);
    for(unsigned i=2;i<12;i+=4){
        save=lines[i];lines[i]=cpu_to_fdt32(1);
        mali_discover(dt);
        assert(arm_count==count+1&&!mali.base&&!arm_device[count].driver);
        arm_count=count;lines[i]=save;
    }
    mali_discover(dt);
    assert(arm_count==count+1&&mali.base==0xfb000000&&mali.irq==126);
    assert(mali_probe()&&!mc_reads);
    pmu[0x290/4]|=2;
    unsigned guards[]={0x14c,0x118,0x120,0x10c};
    for(unsigned i=0;i<4;i++){
        pmu[guards[i]/4]|=1;assert(mali_probe());pmu[guards[i]/4]&=~1u;
    }
    cru[0x908/4]=0x40;assert(mali_probe());cru[0x908/4]=0;
    cru[0xb08/4]=0x20;assert(mali_probe());cru[0xb08/4]=0;
    assert(!mc_reads&&!mc_writes);
    mc_stage(0);mc[0]=0xa8620005;
    assert(mali_probe()&&!arm_device[count].driver);
    mc_stage(0);mc[0x14/4]=0xffff;
    assert(mali_probe()&&!mc_writes);
    mc_stage(0);
    assert(!mali_probe()&&arm_device[count].driver);
    assert(lab_board_command("gpu check",9,1)==73&&!lab_board_command("gpu check",9,0));
    assert(lab_board_command("gpu",3,1)==53);
    mc_carry=1;
    assert(mali_cycles(&mali)==0x100000007ull);
    unsigned char msg[256]={0};
    unsigned used=board_gpu_report(msg,sizeof msg,0);
    assert(used<sizeof msg&&strstr((char*)msg,"a8670005")&&strstr((char*)msg,"shader cores 4"));
    assert(strstr((char*)msg,"GPU cycle counter 4294967303"));
    assert(board_gpu_report(msg,7,0)==7&&!mc_writes);
    unsigned busy[]={0x20,0x28,0x34,0x700,0x704,0x1008,0x2008,0x140,0x154,0x160,
                     0x220,0x240,0x2400,0x25e8,0x25f0};
    for(unsigned i=0;i<sizeof busy/sizeof *busy;i++){
        mc[busy[i]/4]=6;
        assert(!strcmp(mali_cache_start(&mali),"busy")&&!mc_writes&&!mc_route);
        mc[busy[i]/4]=0;
    }
    route_fail=1;assert(strstr(mali_cache_start(&mali),"IRQ")&&!mc_writes);route_fail=0;
    mc_drop=0x304;assert(strstr(mali_cache_start(&mali),"coherency")&&!mc_route);mc_drop=0;
    for(unsigned stage=1;stage<=3;stage++){
        mc_stage(stage);
        unsigned reads=mc_reads,writes=mc_writes;
        now=mali.due-1;mali_service();assert(reads==mc_reads&&writes==mc_writes);
        now++;mali_service();
        assert(!mc_route&&!mali.due&&strstr(mali.result,"timeout")&&!mali_irq(126));
        assert(strstr(mali_cache_start(&mali),"timeout"));
    }
    mc_stage(1);mc_irq(0x400,0);assert(!mc_route&&strstr(mali.result,"unexpected"));
    mc_stage(2);mc_irq(0x20001,1);assert(!mc_route&&strstr(mali.result,"fault"));
    mc_stage(3);mc_drop=0x304;mc_irq(0x600,0);mc_drop=0;
    assert(!mali.count&&strstr(mali.result,"restore")&&!arm_device[count].driver);
    mc_stage(1);cru[0x908/4]=16;
    unsigned reads=mc_reads;
    assert(mali_irq(126)&&!mc_route);mali_service();
    assert(!mali.due&&mc_reads==reads&&strstr(mali.result,"lost"));
    cru[0x908/4]=0;
    mc_stage(3);mc_irq(0x600,0);
    assert(!mc_route&&!mc[0x304/4]&&!mali.due&&mali.count==1);
    assert(board_gpu_report(msg,sizeof msg,1)&&mali.due);
    mc_irq(0x600,1);mc_irq(0x20000,1);mc_irq(0x600,0);
    assert(mali.count==2&&!mali.due&&!mc[10]&&arm_device[count].driver);
    pmu[0x290/4]&=~2u;arm_count=count;now=start;
    puts("PASS Mali-G610 discovery, ownership, L2 IRQ cycles, lost power, faults and three timeouts");
}
