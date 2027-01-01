// Exercise the field positions independently of the driver's descriptors.
static void power_off(void){
    pmu[0x150/4]=0x8a;pmu[0x1a4/4]=128;
    pmu[0x10c/4]=0x6004;pmu[0x110/4]=0x41;
    pmu[0x118/4]=pmu[0x120/4]=0x16004;
    pmu[0x290/4]=pmu[0x1f0/4]=0;
    pmu[0x1f8/4]=1u<<27; // VO1 off, VOP memory retained
    cru[0x8ec/4]=0x927f;cru[0x8f0/4]|=0x60;
    cru[0x8d0/4]|=0x30f;cru[0x8d4/4]|=256;
    rk_fenced=0;
}
static void power_clear(void){
    memset(pmu,0,sizeof pmu);memset(cru,0,sizeof cru);
    rk_fenced=0;
}
static void check_power(void *dt){
    assert(vo_power.island==&rk_vo1&&vop_power.island==&rk_vop);
    // Changing a clock ID must revoke permission to start the domain.
    int pc=fdt_node_offset_by_phandle(dt,rk.power_id);
    int n=fdt_subnode_offset(dt,pc,"power-domain@26");
    fdt32_t *clk=fdt_getprop_w(dt,n,"clocks",NULL);
    assert(clk);
    fdt32_t save=clk[1];clk[1]=clk[3];
    RkPower probe;
    assert(!rk_power_bind(&probe,dt,RK_VO1)&&!probe.island);
    clk[1]=save;
    assert(rk_power_bind(&probe,dt,RK_VO1));
    uint64_t old=hz;hz=1000000;
    power_off();
    unsigned blocked[]={0x10c,0x118,0x120,0x150,0x1a4,0x290};
    unsigned masks[]={8192,16384,8192,2,2,65536};
    for(unsigned j=0;j<6;j++){
        pmu[blocked[j]/4]^=masks[j];
        assert(!rk_power_start(&vop_power));
        pmu[blocked[j]/4]^=masks[j];
        assert(cru[0x8d0/4]==0x30f&&!rk_fenced);
    }
    cru[0xb28/4]=2;assert(!rk_power_start(&vo_power));cru[0xb28/4]=0;
    // A failed clock or power request returns only the clocks we changed.
    unsigned drops[]={0xfd7c08ec,0xfd7c08f0,0xfd8d8150};
    for(unsigned j=0;j<3;j++){
        drop_pad=drops[j];assert(!rk_power_start(&vo_power));drop_pad=0;
        assert(!rk_fenced&&cru[0x8ec/4]==0x927f&&cru[0x8f0/4]==0x60);
    }
    // Lose each hardware acknowledgement. A late status change must
    // never expose an uncertain bus or trigger another power request.
    for(unsigned stop=RK_CHAIN;stop<=RK_BUS;stop++){
        power_off();
        assert(rk_power_start(&vop_power));
        RkPower *p=&vop_power;
        if(stop>RK_CHAIN)pmu[0x1f0/4]=1u<<25;
        if(stop>RK_MEM_OFF)pmu[0x1f8/4]|=1u<<25;
        for(unsigned i=0;i<7&&p->phase!=stop;i++){
            if(p->phase==RK_MEM_ON)pmu[0x1f8/4]&=~(1u<<25);
            if(p->phase==RK_REPAIR)pmu[0x290/4]=1u<<16;
            now=p->due;hdmi_service();
        }
        assert(p->phase==stop&&p->due);
        if(stop==RK_SETTLE)pmu[0x1f0/4]=0;
        if(stop==RK_BUS)pmu[0x120/4]&=~0x6000;
        for(unsigned i=0;i<20&&p->due;i++){now=p->due;hdmi_service();}
        assert(!p->due&&rk_fenced==65536&&pmu[0x1a4/4]==128);
        pmu[0x290/4]=65536;pmu[0x120/4]=pmu[0x118/4]=0;
        assert(!rk_powered(RK_VOP)&&!rk_power_start(p));
    }
    // A detached monitor and cancelled local input must not restart later.
    power_off();
    unsigned transfers=tx_access,reads=input_reads;
    unsigned level=grf[0x384/4];
    grf[0x384/4]=65536;hdmi_level(0);
    assert(vo_power.due&&waiting_tx==1);
    assert(strstr(board_hdmi(1),"powering")&&waiting_rx);
    assert(strstr(board_hdmi(-1),"off")&&!waiting_rx);
    grf[0x384/4]=0;hdmi_level(0);
    assert(!waiting_tx);
    pmu[0x1f8/4]=0;pmu[0x290/4]=1u<<18;
    now=vo_power.due;hdmi_service();
    pmu[0x120/4]=pmu[0x118/4]=0;
    now=vo_power.due;hdmi_service();
    assert(!vo_power.due&&!vop_power.due&&!ddc_next&&!rx.attached&&tx_access==transfers&&input_reads==reads);
    grf[0x384/4]=level;
    power_clear();hz=old;
    puts("PASS display domain ownership, six power faults, late replies, unplug and RX cancellation");
}
static void power_input(void){
    power_off();
    unsigned reads=input_reads;
    assert(rx.base&&!rx.attached&&!waiting_rx);
    assert(strstr(board_hdmi(1),"powering")&&waiting_rx&&!vop_power.due);
    pmu[0x1f8/4]=0;pmu[0x290/4]=1u<<18;
    now=vo_power.due;hdmi_service();
    assert(input_reads==reads&&!rx.attached&&waiting_rx);
    pmu[0x120/4]=pmu[0x118/4]=0x6004;
    now=vo_power.due;hdmi_service();
    assert(!waiting_rx&&rx.attached&&input_reads>reads&&!rk_powered(RK_VOP));
    board_hdmi(-1);
    assert(!rx.attached&&!rx.due);
    power_clear();
    puts("PASS local HDMI capture request wakes VO1 alone and waits for bus ready");
}
// Start both domains concurrently. Delay the bus status beyond its ACK.
static void start_displays(void){
    uint64_t old=hz;hz=1000000;
    unsigned tx_before=tx_access,vop_before=video_reads;
    hdmi_level(0);hdmi_level(1);
    assert(waiting_tx==3&&vo_power.due&&vop_power.due&&rk_fenced==0x50000);
    assert(pmu[0x150/4]==128&&cru[0x8ec/4]==0x8000);
    assert(hdmi_deadline(UINT64_MAX)==now+20);
    pmu[0x1f0/4]=1u<<25;
    pmu[0x1f8/4]=0;pmu[0x290/4]=1u<<18;
    now+=20;hdmi_service();
    assert(pmu[0x110/4]==64&&pmu[0x10c/4]==0x6004&&pmu[0x1a4/4]==128);
    pmu[0x118/4]=0x6004;
    now+=19;hdmi_service();assert(pmu[0x1a4/4]==128);
    now++;hdmi_service();assert(pmu[0x1a4/4]==130&&vo_power.due);
    pmu[0x120/4]=0x6004;
    pmu[0x1f8/4]=1u<<25;
    now+=20;hdmi_service();assert(pmu[0x1a4/4]==128);
    pmu[0x1f8/4]=0;
    now+=20;hdmi_service();assert(!vo_power.due&&rk_powered(RK_VO1));
    assert(cru[0x8ec/4]==0x8048&&(cru[0x8f0/4]&0x60)==0x60);
    pmu[0x290/4]=0x50000;
    now+=20;hdmi_service();assert(pmu[0x10c/4]==4);
    pmu[0x118/4]=4;
    now+=20;hdmi_service();
    assert(tx_access==tx_before&&video_reads==vop_before&&!ddc_next&&waiting_tx==3);
    pmu[0x120/4]=4;
    now=vop_power.due;hz=old;hdmi_service();
    assert(!waiting_tx&&!rk_fenced&&ddc[0].active&&ddc[1].active);
    assert(rk_powered(RK_VOP)&&rk_powered(RK_VO1));
}
