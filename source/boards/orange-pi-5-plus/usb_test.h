static void check_companions(const void *dt,void *alt){
    unsigned count=arm_count;
    memset(ehci_cap,0,sizeof ehci_cap);
    for(unsigned i=0;i<2;i++){
        ehci_cap[i][0]=0x01000020;
        ehci_cap[i][1]=1;
        ohci_regs[i][0]=16;
    }
    pmu[0x290/4]=1u<<25;
    pmu[0x120/4]=0;
    unsigned bad[]={0xc00,0x3000,8,2};
    for(unsigned i=0;i<4;i++){
        cru[0x8a8/4]=bad[i];
        ohci_count=usb2_access=0;
        usb2_discover(dt);
        assert(ohci_count==(i<2)&&usb2_access==(i==0?2:i==1?1:0));
        arm_count=count;
    }
    cru[0x8a8/4]=0;
    cru[0xaac/4]=2;usb2_grf[1][2]=4;
    usb2_access=ohci_count=0;
    usb2_discover(dt);
    assert(!usb2_access&&!ohci_count&&!ehci_count&&arm_count==count+4);
    arm_count=count;
    cru[0xaac/4]=usb2_grf[1][2]=0;
    ehci_cap[0][24]=ehci_cap[1][24]=1;
    ehci_cap[0][8]=1;
    ehci_cap[1][9]=4096;
    companion_writes=0;
    usb2_discover(dt);
    assert(ohci_count==1&&ohci_bus[0].irq==251&&arm_count==count+4&&!companion_writes);
    assert(ehci_count==1&&ehci_bus[0].irq==250);
    arm_count=count;ohci_count=ehci_count=0;
    ehci_cap[1][8]=0x10;
    usb2_discover(dt);
    assert(!ehci_count&&!ohci_count&&!companion_writes);
    arm_count=count;ehci_cap[1][8]=0;
    int peer=fdt_path_offset(alt,"/usb@fc880000");
    assert(peer>0&&!fdt_delprop(alt,peer,"interrupts"));
    usb2_discover(alt);
    assert(!ehci_count&&ohci_count==1&&companion_writes==1);
    assert(ehci_cap[0][24]&&!ehci_cap[1][24]);
    arm_count=count;ohci_count=0;
    ehci_cap[0][25]=0x2000;
    usb2_discover(dt);
    assert(ohci_count==2&&ohci_bus[0].irq==248&&ohci_bus[1].irq==251&&companion_writes==1);
    arm_count=count;ohci_count=ehci_count=0;
    ehci_cap[0][8]=ehci_cap[0][25]=0;
    // A live firmware schedule or absent power cannot be claimed.
    ehci_cap[0][9]=4096;ehci_cap[1][8]=1;
    usb2_discover(dt);
    assert(ehci_count==1&&ehci_bus[0].slot==count&&ehci_bus[0].irq==247);
    arm_count=count;ohci_count=ehci_count=0;
    ehci_cap[1][8]=0;
    usb2_discover(dt);
    assert(ehci_count==2&&ohci_count==2);
    assert(ehci_bus[1].slot==count+1&&ehci_bus[1].irq==250);
    arm_count=count;ohci_count=ehci_count=0;
    assert(!fdt_setprop_string(alt,peer,"status","disabled"));
    usb2_access=0;
    usb2_discover(alt);
    assert(arm_count==count+3&&ehci_count==1&&ohci_count==1&&usb2_access==1);
    arm_count=ARM_DEVICES-1;ehci_count=ohci_count=usb2_access=0;
    usb2_discover(dt);
    assert(arm_count==ARM_DEVICES&&!ehci_count&&!ohci_count&&!usb2_access);
    arm_count=count;
    puts("PASS EHCI/OHCI inventory, absent peer, full registry, gates, IRQs and idle handoff");
}
static void scan_usb(const void *dt,unsigned expected,unsigned accessed){
    unsigned first=arm_count;
    host_count=usb_reads[0]=usb_reads[1]=0;
    dwc3_discover(dt);
    assert(host_first==first&&arm_count==first+2&&host_count==expected);
    for(unsigned i=0;i<2;i++)assert(!!usb_reads[i]==((accessed>>i)&1));
    for(unsigned i=0;i<host_count;i++){
        assert(hosts[i].key==i&&hosts[i].next_class==(i+1<host_count));
        assert(arm_device[first+i].irq==252+(hosts[i].bar[0]==0xfc400000));
    }
    arm_count=first;
}
static void check_hosts(const void *dt){
    rk_resources(dt);
    unsigned saved=pmu[0x290/4],idle=pmu[0x120/4];
    pmu[0x290/4]=0;pmu[0x120/4]=0;
    memset(usb_regs,0,sizeof usb_regs);
    memset(usb_grf,0,sizeof usb_grf);
    for(unsigned i=0;i<2;i++){
        usb_regs[i][0x120/4]=0x33310000;
        usb_regs[i][0x140/4]=i?1:2;
        usb_regs[i][0x110/4]=0x1000;
    }
    scan_usb(dt,0,0);
    pmu[0x290/4]=1u<<25;pmu[0x120/4]=1u<<20;
    scan_usb(dt,0,0);
    pmu[0x120/4]=0;
    scan_usb(dt,1,3); // inspect GCTL, but never start a host without A-valid
    assert(hosts[0].bar[0]==0xfc400000);
    uint32_t iman=0;
    route_fail=1;
    assert(!board_usb_irq(0,&iman)&&!usb_host_irq(253));
    route_fail=0;
    assert(board_usb_irq(0,&iman)&&!board_usb_irq(0,&iman));
    assert(!usb_route_irq(1,253,&iman)&&!usb_host_irq(254));
    assert(usb_host_irq(253)&&!iman);
    uint64_t before=usb_irqs;
    iman=1;
    assert(usb_host_irq(253)&&usb_irqs==before+1&&iman==3);
    route_fail=1;
    assert(!board_usb_irq(0,NULL)&&usb_route[0].iman==&iman);
    route_fail=0;
    assert(board_usb_irq(0,NULL)&&!usb_host_irq(253)&&!board_usb_irq(1,NULL));
    usb_grf[0][0xc0/4]=128;
    for(unsigned i=0;i<2;i++){
        unsigned keep=3^(1u<<i);
        uint32_t *regs=usb_regs[i];
        for(unsigned b=4;b<7;b++){
            cru[0x8a8/4]=1u<<(b+i*3);
            scan_usb(dt,1,keep);
        }
        cru[0x8a8/4]=0;
        cru[0xaa8/4]=16u<<(3*i);scan_usb(dt,1,keep);cru[0xaa8/4]=0;
        cru[0xb20/4]=256u<<i;scan_usb(dt,1,keep);cru[0xb20/4]=0;
        usb_grf[i][3]=2048;scan_usb(dt,1,keep);usb_grf[i][3]=0;
        for(unsigned role=0x1800;role<=0x3000;role+=0x800){
            regs[0x110/4]=role;scan_usb(dt,1,3);
        }
        regs[0x110/4]=0x1000;
        regs[0x120/4]=0;scan_usb(dt,1,3);regs[0x120/4]=0x33310000;
        regs[0x140/4]=0;scan_usb(dt,1,3);regs[0x140/4]=2;
        regs[0x200/4]=1u<<31;scan_usb(dt,1,3);regs[0x200/4]=0;
        regs[0x2c0/4]=1u<<31;scan_usb(dt,1,3);regs[0x2c0/4]=0;
    }
    scan_usb(dt,2,3);
    // A peripheral never consumes a host slot. An active or unpowered
    // controller stays in inventory without a driver.
    uint32_t *p=usb_regs[0];
    p[0x110/4]=0x2000;p[0x14c/4]=4|(8<<12)|(4<<18);
    p[0x70c/4]=1u<<22;
    scan_usb(dt,1,3);
    assert(!d3_port.base);
    usb_grf[0][0xc0/4]=0;
    scan_usb(dt,1,3);
    assert(vbus.available&&d3_port.base==0xfc000000&&!d3_session());
    usb_grf[0][0x10/4]=8;scan_usb(dt,1,2);
    assert(!vbus.available&&!d3_port.base);
    usb_grf[0][0x10/4]=0;
    usb_grf[0][0x80/4]=16;scan_usb(dt,1,2);
    assert(!vbus.available&&!d3_port.base);
    usb_grf[0][0x80/4]=0;
    puts("PASS USB-C cold peripheral, shared PHY IRQ guard and forced VBUS exclusion");
    usb_grf[0][0xc0/4]=64;
    unsigned reg[]={0x704,0x70c,0x408,0x40c,0x720,0x14c,0x140};
    unsigned bad[]={1u<<31,0,256,4,1,4|(8<<12)|(8<<18),1};
    for(unsigned i=0;i<sizeof reg/sizeof *reg;i++){
        uint32_t *v=p+reg[i]/4,old=*v;
        *v=bad[i];scan_usb(dt,1,3);assert(!d3_port.base);*v=old;
    }
    scan_usb(dt,1,3);
    assert(d3_session()&&d3_port.base==0xfc000000&&d3_port.irq==252&&d3_port.in==4&&d3_port.out==4);
    assert(d3_port.slot==arm_count+1&&hosts[0].bar[0]==0xfc400000);
    assert(!d3_port.super);
    p[0x14c/4]|=1;scan_usb(dt,1,3);assert(d3_port.super);
    p[0x2c0/4]=1u<<17;scan_usb(dt,1,3);assert(d3_port.base&&!d3_port.super);
    p[0x2c0/4]=0;
    usb_grf[0][0xc0/4]=128;
    p[0x110/4]=0x1000;scan_usb(dt,2,3);
    assert(!d3_port.base);
    puts("PASS USB-C peripheral handoff, live owner exclusion and parallel xHCI host");
    uint32_t irq[2]={1,1};
    assert(board_usb_irq(0,irq)&&board_usb_irq(1,irq+1));
    assert(usb_host_irq(arm_device[host_first+1].irq)&&irq[1]==3&&irq[0]==1);
    assert(board_usb_irq(1,NULL)&&usb_host_irq(arm_device[host_first].irq)&&irq[0]==3);
    assert(board_usb_irq(0,NULL));
    // Try alternate firmware descriptions without editing the caller's tree.
    static _Alignas(8) char alt[600*1024];
    assert(!fdt_open_into(dt,alt,sizeof alt));
    int phy=fdt_path_offset(alt,"/syscon@fd5d0000/usb2phy@0");
    assert(phy>=0&&!fdt_delprop(alt,phy,"interrupts"));
    usb_grf[0][0xc0/4]=0;p[0x110/4]=0x2000;
    scan_usb(alt,1,2);assert(!vbus.available&&!d3_port.base);
    usb_grf[0][0xc0/4]=64;
    scan_usb(alt,1,3);assert(!vbus.available&&d3_port.base&&d3_session());
    usb_grf[0][0xc0/4]=128;p[0x110/4]=0x1000;
    int n=fdt_path_offset(alt,"/usb@fc000000");
    assert(n>=0&&!fdt_setprop_u32(alt,n,"iommus",1));
    scan_usb(alt,1,2);
    assert(!fdt_delprop(alt,n,"iommus"));
    assert(!fdt_setprop_string(alt,n,"dr_mode","peripheral"));
    scan_usb(alt,1,2);
    assert(!fdt_setprop_string(alt,n,"maximum-speed","high-speed"));
    int chosen=fdt_path_offset(alt,"/chosen");
    if(chosen<0)chosen=fdt_add_subnode(alt,0,"chosen");
    assert(chosen>=0);
    usb_grf[0][0xc0/4]=64;p[0x110/4]=0x2000;
    fdt32_t id[]={cpu_to_fdt32(0x1234),cpu_to_fdt32(0x5678)};
    assert(!fdt_setprop(alt,chosen,"native,usb-identity",id,sizeof id));
    scan_usb(alt,1,3);assert(!d3_port.super&&d3_port.vid==0x1234&&d3_port.pid==0x5678);
    assert(!fdt_setprop(alt,chosen,"native,usb-identity",id,4));
    scan_usb(alt,1,3);assert(!d3_port.vid&&!d3_port.pid);
    id[1]=cpu_to_fdt32(65536);
    assert(!fdt_setprop(alt,chosen,"native,usb-identity",id,sizeof id));
    scan_usb(alt,1,3);assert(!d3_port.vid&&!d3_port.pid);
    usb_grf[0][0xc0/4]=128;p[0x110/4]=0x1000;
    n=fdt_path_offset(alt,"/usb@fc000000");
    puts("PASS shared USB identity handoff, short property and out-of-range product");
    assert(!fdt_setprop_string(alt,n,"dr_mode","otg"));
    n=fdt_path_offset(alt,"/usb@fcd00000");
    assert(n>=0&&!fdt_setprop_string(alt,n,"status","okay"));
    pmu[0x290/4]|=1u<<20;
    memcpy(usb_regs[2],usb_regs[1],sizeof usb_regs[2]);
    unsigned count=arm_count;
    host_count=0;
    dwc3_discover(alt);
    assert(arm_count==count+3&&host_count==2); // PCIe still owns PHY2
    int owner=-1;
    do owner=fdt_node_offset_by_compatible(alt,owner,"rockchip,rk3588-pcie");
    while(owner>=0&&prop(alt,owner,"linux,pci-domain")!=3);
    assert(owner>=0&&!fdt_setprop_string(alt,owner,"status","disabled"));
    arm_count=count;host_count=0;
    dwc3_discover(alt);
    assert(arm_count==count+3&&host_count==3&&!hosts[2].next_class);
    arm_count=count;host_count=0;
    check_companions(dt,alt);
    pmu[0x290/4]=saved;pmu[0x120/4]=idle;
    puts("PASS DWC3 clocks, resets, USB-C host handoff, isolation and independent IRQs");
}
