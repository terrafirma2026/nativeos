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
static void check_tx_pins(void){
    assert(ddc[0].pins&&ddc[1].pins&&hdmi[0].hpd&&hdmi[1].hpd);
    memset(phygrf,0,sizeof phygrf);
    tx_vo[3]=tx_vo[6]=0x2000;tx_vo[9]=8;
    ddc_mux[0]=0xa00b;ddc_mux[1]=0xabc;ddc_mux[2]=0xaaa0;
    cru[0x844/4]=0x14;
    unsigned regs[]={0xc144,0xc148,0xc244,0xc248,0xc08c,0xc090};
    unsigned saved[]={0xffff,0xffff,4,2,0x1234,0xabcd};
    for(unsigned j=0;j<6;j++)pads[regs[j]/4]=saved[j];
    // A pin on either half of bank 4 may already be driven or interrupting.
    unsigned *busy[]={gpio4+2,gpio4+3,gpio4+4,gpio4+5,cru+0xa44/4,
                     cru+0x804/4,tx[0]+0x3024/4,phygrf[0],ddc_mux+1};
    unsigned bit[]={32768,1,32768,1,16,2,1,1,0x1000};
    for(unsigned j=0;j<sizeof busy/sizeof *busy;j++){
        *busy[j]^=bit[j];
        hdmi_level(0);
        *busy[j]^=bit[j];
        assert(!ddc_next&&tx_vo[9]==8&&ddc_mux[1]==0xabc&&cru[0x844/4]==0x14);
    }
    // Reject a lost write anywhere in the group, including the last grant.
    unsigned faults[]={0xfd5fc144,0xfd5fc148,0xfd5fc244,0xfd5fc248,
        0xfd5fc08c,0xfd5fc090,0xfd5f808c,0xfd5f8090,0xfd5a800c,0xfd5a8024};
    for(unsigned j=0;j<sizeof faults/sizeof *faults;j++){
        drop_pad=faults[j];hdmi_level(0);drop_pad=0;
        assert(!ddc_next&&tx_vo[3]==0x2000&&tx_vo[9]==8&&cru[0x844/4]==0x14);
        assert(ddc_mux[1]==0xabc&&ddc_mux[2]==0xaaa0);
        for(unsigned k=0;k<6;k++)assert(pads[regs[k]/4]==saved[k]);
    }
    tx[0][32]=0;drop_pad=0xfde80080;hdmi_level(0);drop_pad=0;
    assert(!ddc_next&&tx_vo[3]==0x2000&&tx_vo[9]==8&&ddc_mux[1]==0xabc&&ddc_mux[2]==0xaaa0);
    pads[0xa138/4]=0xffff;pads[0xa074/4]=0xc00c;pads[0xa238/4]=3;
    hdmi_level(0);hdmi_level(1);
    assert(ddc[0].active&&ddc[1].active&&cru[0x844/4]==0x14);
    assert(tx_vo[3]==0x2e00&&tx_vo[6]==0x2e00&&tx_vo[9]==0x1408);
    assert(ddc_mux[0]==0xa55b&&ddc_mux[1]==0x5abc&&ddc_mux[2]==0xaaa5);
    assert(pads[0xc144/4]==0x3fff&&pads[0xc148/4]==0xfffc);
    assert(pads[0xc244/4]==132&&pads[0xc248/4]==3);
    assert(pads[0xc08c/4]==0x5234&&pads[0xc090/4]==0xabc1);
    assert(pads[0xa138/4]==0xc3ff&&pads[0xa074/4]==0xc51c&&pads[0xa238/4]==99);
    for(unsigned j=0;j<128;j++)for(unsigned i=0;i<2;i++)ddc_byte(i,j,edid[j]);
    ddc_dispatch();
    assert(!ddc_next&&arm_ports[0].sink&&arm_ports[1].sink);
    cru[0x844/4]=0;
    puts("PASS HDMI pin groups, GPIO ownership, clock restoration, pin and timer write faults and dual EDID");
}
static void check_input_pins(void){
    assert(rx.pins&&!rx.attached);
    memset(input,0,sizeof input);
    mux_d[0]=0x9c;mux_d[1]=0xab00;
    pads[0xa13c/4]=0xffff;
    pmu[0x290/4]=1<<18;
    assert(!strcmp(board_hdmi(0),"HDMI IN off")&&mux_d[0]==0x9c);
    input[0x4414/4]=2;
    assert(strstr(board_hdmi(1),"busy")&&mux_d[0]==0x9c);
    input[0x4414/4]=0;
    gpio3[5]=1u<<10;
    assert(strstr(board_hdmi(1),"pins")&&!rx.attached&&mux_d[0]==0x9c);
    gpio3[5]=0;drop_pad=0xfd5f807c;
    assert(strstr(board_hdmi(1),"pins")&&!rx.attached&&mux_d[0]==0x9c);
    assert(pads[0xa13c/4]==0xffff);
    drop_pad=0;
    board_hdmi(1);
    assert(rx.attached&&mux_d[0]==0x559c&&mux_d[1]==0xab05&&pads[0xa13c/4]==0xfc0f);
    board_hdmi(-1);
    pmu[0x290/4]=0;
    puts("PASS HDMI input routes only on local request and preserves busy GPIO and CEC");
}
static void check_ddc(void){
    assert(ddc[0].base==0xfde80000&&ddc[1].base==0xfdea0000);
    memset(tx,0,sizeof tx);
    grf[0x384/4]=0x1010000;
    pmu[0x290/4]=1<<18;
    tx_vo[3]=tx_vo[6]=0xe00;tx_vo[9]=0x1400;
    ddc_mux[0]=0x550;ddc_mux[1]=0x5000;ddc_mux[2]=5;
    check_ddc_clocks();
    check_tx_pins();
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
