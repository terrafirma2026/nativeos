static int bind_nic(uintptr_t base,unsigned irq,unsigned slot){
    assert(base==atu[2]&&irq==(domain==3?277:282));
    assert(arm_device[slot].id==0x812510ec&&arm_device[slot].irq==irq);
    assert(arm_device[slot].parent==rk_parent[domain]&&arm_device[slot].parent<=slot);
    assert(arm_device[slot].bdf==((domain*16+1)<<8));
    return !route_fail;
}
static void check_cold_nvme(const void *dt){
    const uint32_t cfg=0xf0000000;
    const uintptr_t db=0xa40000000ULL;
    ArmNvme dev;
    config[1]=0x80100000;
    config[4]=4;
    bar_mask[0]=0xffffc000;
    bar_mask[1]=~0u;
    endpoint_regs[2]=0x10400;
    pci_writes=0;
    assert(pci_nvme_endpoint(dt,0,&dev)==cfg&&!dev.mmio&&!pci_writes&&config[4]==4);
    assert(pci_nvme_endpoint(dt,1,&dev)&&dev.mmio==atu[2]);
    assert(config[1]==0x80100006&&config[4]==(atu[2]|4));
    // Already mapped but bus mastering disabled. Do not re-probe.
    config[1]&=~4;
    pci_writes=0;
    assert(pci_nvme_endpoint(dt,1,&dev)&&pci_writes==1);
    config[1]&=~6;
    config[4]=4;
    uint32_t saved[16],window[sizeof atu/4];
    memcpy(saved,dbi,sizeof dbi);
    memcpy(window,atu,sizeof atu);
    memset(atu,0,sizeof atu);
    dbi[1]=0x80000000;dbi[6]=dbi[8]=0;
    assert(!pci_nvme_endpoint(dt,0,&dev)&&!dbi[6]);
    struct {uint32_t *reg,mask;} bad[]={
        {config+3,0x800000},{config+1,4},{config+12,1},{config+5,1},
        {config+16,1u<<31},{config+1,1024},{config+2,256},
        {bar_mask,0x1000},{bar_mask,0x3000},{bar_mask+1,1},
        {endpoint_regs+2,0x10400},{endpoint_regs+5,1},{endpoint_regs+7,1},
        {atu+1,1u<<31},{dbi+3,1<<16}
    };
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        *bad[i].reg^=bad[i].mask;
        assert(!pci_nvme_endpoint(dt,1,&dev));
        *bad[i].reg^=bad[i].mask;
        assert(!dbi[6]&&!dbi[8]&&dbi[1]==0x80000000&&!atu[1]&&!atu[129]);
        assert(config[1]==0x80100000&&config[4]==4&&!config[5]);
    }
    const uintptr_t fail[]={db+24,db+32,db+4,db+0x300004,db+0x300008,
                            db+0x300214,db+0x300204,cfg+4,cfg+16};
    for(unsigned i=0;i<sizeof fail/sizeof *fail;i++){
        dropped=fail[i];
        assert(!pci_nvme_endpoint(dt,1,&dev)&&!dropped);
        assert(!dbi[6]&&!dbi[8]&&dbi[1]==0x80000000&&!atu[1]&&!atu[129]);
        assert(config[1]==0x80100000&&config[4]==4&&!config[5]);
    }
    assert(pci_nvme_endpoint(dt,1,&dev)&&dev.mmio==cfg+0x200000);
    assert(dbi[6]==0xf0100&&dbi[1]==0x80000006&&dbi[8]==saved[8]);
    assert(atu[1]==0x80000000&&atu[2]==atu[5]&&atu[2]==dev.mmio&&!atu[129]);
    memcpy(dbi,saved,sizeof dbi);
    memcpy(atu,window,sizeof atu);
    memset(bar_mask,0,sizeof bar_mask);
    memset(endpoint_regs,0,sizeof endpoint_regs);
    puts("PASS Live inventory, cold NVMe bridge, BAR sizing, status preservation and fault rollback");
}
static void check_cold_port(const void *dt,const RkRoot *r,const PciMatch *nic){
    RkEndpoint ep;
    config[1]=0x100000;
    config[4]=1; // I/O, never enabled
    config[6]=4;
    config[8]=4;
    bar_mask[2]=0xffff0000;bar_mask[3]=~0u;
    bar_mask[4]=0xffffc000;bar_mask[5]=~0u;
    endpoint_regs[0]=0x02020202;
    endpoint_regs[16]=0x64100000;
    endpoint_regs[13]=0x0c000000;
    assert(!rk_pcie(dt,r,nic,1,&ep)&&config[6]==4&&config[8]==4&&config[1]==0x100000);
    endpoint_regs[13]=0;
    config[6]=config[8]=atu[2]|4; // colliding firmware assignments
    assert(!rk_pcie(dt,r,nic,1,&ep)&&config[6]==config[8]&&config[1]==0x100000);
    config[6]=4;config[8]=(atu[2]+0x10000)|4;
    assert(rk_pcie(dt,r,nic,1,&ep)&&ep.base==atu[2]&&config[8]==((atu[2]+0x10000)|4));
    config[1]&=~6;
    config[6]=config[8]=4;
    assert(rk_pcie(dt,r,nic,1,&ep)&&ep.base==atu[2]);
    assert(config[4]==1&&config[6]==(atu[2]|4)&&config[8]==((atu[2]+0x10000)|4));
    assert(config[1]==0x100006&&ep.irq==r->irq);
    config[1]&=~6;
    config[6]=config[8]=0; // 32-bit BARs
    bar_mask[3]=bar_mask[5]=0;
    assert(rk_pcie(dt,r,nic,1,&ep)&&config[6]==atu[2]&&config[8]==atu[2]+0x10000);
    config[8]=0;
    memset(bar_mask,0,sizeof bar_mask);
    memset(endpoint_regs,0,sizeof endpoint_regs);
}
static void check_pcie(const void *dt){
    unsigned initial=arm_count;
    static _Alignas(8) char alt[600*1024];
    assert(!fdt_open_into(dt,alt,sizeof alt));
    rk_pci_discover(alt);
    int peer=rk_bus[3];
    assert(peer>0&&!fdt_setprop_u32(alt,peer,"linux,pci-domain",0));
    arm_count=initial;rk_pci_discover(alt);
    ArmNvme absent;
    assert(rk_bus[0]<0&&!rk_bus[3]&&!pci_nvme_endpoint(alt,1,&absent));
    assert(!fdt_delprop(alt,peer,"linux,pci-domain"));
    arm_count=initial;rk_pci_discover(alt);
    assert(rk_bus[0]>0&&!rk_bus[3]);
    arm_count=initial;rk_pci_discover(dt);
    assert(rk_bus[0]>0&&rk_bus[3]>0&&rk_bus[4]>0&&arm_count>=initial+3);
    ArmNvme dev;
    pmu[0x290/4]=(1u<<20)|(1u<<22);
    pcie[0x300/4]=0x30011;
    dbi[3]=1<<16;dbi[8]=0xf0f0f020;
    dbi[1]=6;dbi[6]=0xff0100;
    atu[1]=0x80000000;atu[2]=atu[5]=0xf0200000;atu[4]=0xf0ffffff;
    uint32_t io[7]={2,0x80000000,0xf0100000,0,0xf01fffff,0xf0100000,0};
    memcpy(atu+128,io,sizeof io);
    config[0]=0x12348086;config[1]=0x100006;config[2]=0x01080200;
    config[4]=0xf0200004;config[15]=0x100;config[13]=0x40;config[16]=17;
    assert(pci_nvme_endpoint(dt,1,&dev)&&dev.irq==292&&dev.mmio==0xf0200000&&dev.id==config[0]);
    assert(dev.bdf==0x100&&dev.parent&&dev.parent==rk_parent[0]);
    assert(!memcmp(atu+128,io,sizeof io));
    struct {uint32_t *reg,bit;} reject[]={
        {pmu+0x290/4,1<<20},{pmu+0x290/4,1<<22},{pmu+0x120/4,1<<21},{cru+0x880/4,1<<13},
        {pcie+0x300/4,1<<16},{dbi+6,256},{dbi+8,0x10},{dbi+15,1u<<22},{atu+8,1},{smmu+8,1},{smmu+9,1},{smmu+17,1<<20},
        {config+1,1024},{config+2,256},{config+4,1},{config+5,1},{config+15,256},
        {config+16,1u<<31},{config+16,0x4000},{atu+5,4096},{atu+1,1u<<31}
    };
    for(unsigned i=0;i<sizeof reject/sizeof *reject;i++){
        *reject[i].reg^=reject[i].bit;
        assert(!pci_nvme_endpoint(dt,1,&dev)&&!memcmp(atu+128,io,sizeof io));
        *reject[i].reg^=reject[i].bit;
    }
    pcie[7]=15;
    pci_nvme_unmask();
    assert(pcie[7]==14);
    // A smaller firmware range is valid if it stays inside this root.
    assert(!fdt_open_into(dt,alt,sizeof alt));
    int len;
    fdt32_t *ranges=fdt_getprop_w(alt,rk_bus[0],"ranges",&len);
    assert(ranges&&len==84&&fdt32_to_cpu(ranges[7])==0x02000000);
    ranges[13]=cpu_to_fdt32(0x100000);
    assert(pci_nvme_endpoint(alt,1,&dev));
    ranges[11]=cpu_to_fdt32(0xf0300000);
    assert(!pci_nvme_endpoint(alt,1,&dev));
    ranges[9]=ranges[11]=cpu_to_fdt32(0xf0100000);
    assert(!pci_nvme_endpoint(alt,1,&dev));
    ranges[9]=ranges[11]=cpu_to_fdt32(0xf0200000);
    ranges[13]=cpu_to_fdt32(0xfff00000);
    assert(!pci_nvme_endpoint(alt,1,&dev));
    check_cold_nvme(dt);
    const PciMatch nic={0x020000,0x812510ec,2,0x5000,rtl_idle};
    for(unsigned i=1;i<=2;i++){
        RkEndpoint ep;
        const RkRoot *r=rk_roots+i;
        domain=i+2;
        unsigned cf=0xf0000000+domain*0x1000000;
        atu[2]=atu[5]=cf+0x200000;atu[4]=cf+0xffffff;
        dbi[8]=((cf+0xf00000)|(atu[2]>>16));
        config[0]=nic.id;config[2]=nic.cls<<8;config[6]=atu[2]|4;
        dbi[6]=0xff0100+domain*0x1010;
        assert(rk_pcie(dt,r,&nic,1,&ep)&&ep.base==atu[2]&&ep.irq==r->irq);
        dbi[6]=0xff0100;
        assert(rk_pcie(dt,r,&nic,1,&ep)&&ep.apb==0xfe150000+domain*65536);
        // Gate the peer. A declined binding stays inventoried with INTA masked.
        unsigned saved=arm_count;
        cru[0x880/4+6]=1u<<rk_roots[3-i].bit;
        pcie[7]=15;route_fail=1;
        rk_ethernet(dt,bind_nic);
        assert(arm_count==saved+1&&pcie[7]==15);
        arm_count=saved;route_fail=0;
        rk_ethernet(dt,bind_nic);
        assert(arm_count==saved+1&&pcie[7]==14);
        arm_count=saved;
        cru[0x880/4+6]=0;
        struct {uint32_t *p,mask;} bad[]={
            {config,1},{config+7,1},{config+6,1},{config+2,256},{dbi+6,1},
            {cru+0x880/4+6,1u<<r->bit},{smmu+8,1},{config+1,1024},
            {atu+4,0xffffff^0x203fff}
        };
        for(unsigned j=0;j<sizeof bad/sizeof *bad;j++){
            *bad[j].p^=bad[j].mask;
            assert(!rk_pcie(dt,r,&nic,1,&ep)&&!memcmp(atu+128,io,sizeof io));
            *bad[j].p^=bad[j].mask;
        }
        check_cold_port(dt,r,&nic);
    }
    domain=0;
    arm_count=initial;
    puts("PASS both RK3588 Ethernet roots, local and domain buses, DMA and BAR bounds");
    puts("PASS RK3588 M.2 handoff, CFG0 restore, direct DMA checks and legacy IRQ routing");
}
