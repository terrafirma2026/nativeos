// Simulate two independent transmitters, each returning one byte per IRQ.
static void ddc_byte(unsigned i,unsigned index,unsigned value){
    uint32_t *regs=tx[i];
    assert(regs[0x3024/4]==5&&regs[0xf4/4]==((index&255)<<12|0xa00|(index<256?4:16)));
    if(index>=256)assert(regs[0xf8/4]==(0x30|((index>>8)<<7)));
    regs[0x10c/4]=value;
    regs[0x3020/4]=1;
    assert(hdmi_irq(204+4*i)&&!regs[0x3020/4]);
}
static void check_ddc_clocks(void){
    // A stopped PLL or another bus owner must leave the clock gates intact.
    cru[0x8f0/4]=0x8800;cru[0x8f4/4]=0x285;
    cru[0x500/4]=2;cru[0x280/4]=4;
    cru[0x1c0/4]=100;cru[0x1c4/4]=65;
    hdmi_level(0);
    assert(!ddc_next&&!tx[0][32]&&cru[0x8f0/4]==0x8800&&cru[0x8f4/4]==0x285);
    cru[0x1d8/4]=0x8000;
    tx[1][0x140/4]=16;hdmi_level(1);
    assert(!ddc_next&&!tx[1][32]&&cru[0x8f4/4]==0x285);
    tx[1][0x140/4]=0;
    route_fail=1;hdmi_level(1);route_fail=0;
    assert(!ddc_next&&!tx[1][32]&&cru[0x8f4/4]==0x285);
    hdmi_level(0);hdmi_level(1);
    assert(cru[0x8f0/4]==0x8000&&cru[0x8f4/4]==0x200);
    for(unsigned i=0;i<2;i++){
        assert(tx[i][32]==400000000&&tx[i][0xe4/4]==0x085c085c&&ddc[i].active);
        ddc_byte(i,0,0);
    }
    ddc_plug(0,0);
    assert(cru[0x8f0/4]==0x8800&&cru[0x8f4/4]==0x201&&ddc[1].active);
    now=ddc_next;ddc_dispatch();
    assert(!ddc_next&&cru[0x8f4/4]==0x285&&!hdmi_irq(208));
    // CPLL, half-divider, disabled parent, fractional feedback and invalid mux.
    cru[0x280/4]|=256;cru[0x1a0/4]=100;cru[0x1a4/4]=65;cru[0x1b8/4]=0x8000;
    cru[0x500/4]=33;assert(ddc_ref_hz()==600000000);
    cru[0x500/4]=64;cru[0x574/4]=132;assert(ddc_ref_hz()==480000000);
    cru[0x904/4]=512;assert(!ddc_ref_hz());cru[0x904/4]=0;
    cru[0x1a8/4]=0x8000;assert(ddc_ref_hz()==477600000);
    cru[0x500/4]=96;assert(!ddc_ref_hz());
    cru[0x500/4]=cru[0x280/4]=cru[0x574/4]=0;
    cru[0x1a0/4]=cru[0x1a4/4]=cru[0x1a8/4]=cru[0x1b8/4]=0;
    cru[0x1c0/4]=cru[0x1c4/4]=cru[0x1d8/4]=0;
    cru[0x8f0/4]=cru[0x8f4/4]=0;
    assert(ddc_ref_hz()==24000000);
    puts("PASS dual HDMI DDC timer startup, reference clocks, shared gates and independent release");
}
static void check_ddc(void){
    assert(ddc[0].base==0xfde80000&&ddc[1].base==0xfdea0000);
    memset(tx,0,sizeof tx);
    grf[0x384/4]=0x1010000;
    pmu[0x290/4]=1<<18;
    tx_vo[3]=tx_vo[6]=0xe00;tx_vo[9]=0x1400;
    ddc_mux[0]=0x550;ddc_mux[1]=0x5000;ddc_mux[2]=5;
    check_ddc_clocks();
    tx_access=0;
    for(unsigned i=0;i<2;i++){
        cru[0x8ec/4]=1;hdmi_level(i);cru[0x8ec/4]=0;
        cru[0xaf4/4]=i?128:1;hdmi_level(i);cru[0xaf4/4]=0;
        tx_vo[9]^=1u<<(10+2*i);hdmi_level(i);tx_vo[9]^=1u<<(10+2*i);
        ddc_mux[!i]^=0xffff;hdmi_level(i);ddc_mux[!i]^=0xffff;
    }
    assert(!tx_access&&!ddc_next);
    tx[0][0x3024/4]=8;hdmi_level(0);
    assert(!ddc_next&&tx[0][0x3024/4]==8);tx[0][0x3024/4]=0;
    route_fail=1;hdmi_level(0);route_fail=0;assert(!ddc_next);
    hdmi_level(0);now++;hdmi_level(1);
    assert(ddc_next==now+hz-1&&hdmi_deadline(now+hz*2)==ddc_next);
    assert(!hdmi_irq(204)&&!hdmi_irq(208));
    unsigned before=changed;
    for(unsigned j=0;j<128;j++){
        ddc_byte(1,j,edid[j]);
        ddc_byte(0,j,j==126?2:edid[j]-(j==127?2:0));
    }
    assert(ddc_pending==2&&hdmi_pending());hdmi_service();
    assert(changed==before+1&&ddc_next==ddc[0].due);
    assert(!strcmp(arm_device[hdmi[1].index].name,"HDMI OUT 1 NativeOS RX EDID 1920x1080"));
    for(unsigned j=128;j<384;j++)ddc_byte(0,j,0);
    ddc_dispatch();
    assert(!ddc_pending&&!ddc_next&&!strcmp(arm_device[hdmi[0].index].name,"HDMI OUT 0 NativeOS RX EDID 1920x1080"));
    assert(arm_ports[0].sink&&arm_ports[0].sink==arm_ports[1].sink);
    hdmi_level(0);
    assert(!arm_ports[0].sink);
    tx[0][0x3020/4]=5;
    assert(hdmi_irq(204));ddc_dispatch();
    assert(tx[0][0xec/4]==1&&!ddc_next&&!ddc[0].used);
    hdmi_level(0);now=ddc_next-1;ddc_dispatch();assert(ddc[0].active);
    now++;ddc_dispatch();assert(!ddc_next&&!hdmi_irq(204));
    for(unsigned test=0;test<2;test++){
        hdmi_level(0);
        for(unsigned j=0;j<128;j++)ddc_byte(0,j,test&&j==126?255:edid[j]^(j==48));
        ddc_dispatch();
        assert(!ddc_next&&strstr(arm_device[hdmi[0].index].name,"present"));
    }
    hdmi_level(1);ddc_byte(1,0,0);
    grf[0x384/4]=0;
    assert(hdmi_irq(393));ddc_byte(1,1,255);
    now=hdmi_due;hdmi_service();
    assert(!ddc_pending&&!ddc_next&&!tx[1][0x3024/4]&&strstr(arm_device[hdmi[1].index].name,"absent"));
    pmu[0x290/4]=0;
    puts("PASS HDMI TX dual EDID, extended segments, ownership, NACK, lost IRQ, bad data and unplug");
}
