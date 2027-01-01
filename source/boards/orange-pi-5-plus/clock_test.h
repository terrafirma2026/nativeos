// Model three independently clocked groups on both shipped firmware trees.
static void check_clocks(void *dt){
    RkBoard cpu={0};
    rk_cpu_nodes(dt,&cpu);
    assert(cpu.cpus==254);
    for(unsigned i=0;i<8;i++){
        assert(cpu.cpu_node[i]>0);
        arm_cpu[i].midr=i<4?0x412fd050:0x414fd0b1;
        assert(!strcmp(arm_cpu_model(i),i<4?"Cortex-A55":"Cortex-A76"));
    }
    arm_cpu[0].midr=0x511fd050;
    assert(!strcmp(arm_cpu_model(0),"ARM64"));
    arm_cpu[0].midr=0;
    assert(!strcmp(arm_cpu_model(0),"Unavailable"));
    unsigned saved=hw.psci;
    scmi_calls=scmi_fault=0;
    hw.psci=2;scmi[1]=1;
    rk_cpu_clocks(dt,cpu.cpu_node);
    hw.psci=1;scmi[1]=0;
    rk_cpu_clocks(dt,cpu.cpu_node);
    assert(!scmi_calls);
    for(unsigned fault=1;fault<=8;fault++){
        scmi[1]=1;scmi_fault=fault;
        rk_cpu_clocks(dt,cpu.cpu_node);
        for(unsigned i=0;i<8;i++)assert(!arm_cpu[i].boot_mhz);
    }
    scmi_fault=scmi_calls=0;scmi[1]=1;
    rk_cpu_clocks(dt,cpu.cpu_node);
    assert(scmi_calls==3);
    for(unsigned i=0;i<8;i++)assert(arm_cpu[i].boot_mhz==(i<4?1416:i<6?2016:2208));
    unsigned char msg[512]={0};
    for(int i=0;i<100;i++)assert(board_sensor_report(msg,sizeof msg)<sizeof msg);
    assert(strstr((char *)msg,"Little boot 1416 MHz")&&strstr((char *)msg,"Big 0-1 boot 2016 MHz"));
    assert(strstr((char *)msg,"Big 2-3 boot 2208 MHz")&&scmi_calls==3);
    memset(arm_cpu,0,sizeof arm_cpu);
    int n=cpu.cpu_node[4];
    const fdt32_t *clk=dt_cells(dt,n,"clocks",2);
    fdt32_t pair[]={clk[0],cpu_to_fdt32(3)};
    assert(!fdt_setprop_inplace(dt,n,"clocks",pair,sizeof pair));
    rk_cpu_clocks(dt,cpu.cpu_node);
    assert(scmi_calls==5&&!arm_cpu[4].boot_mhz&&!arm_cpu[5].boot_mhz);
    assert(arm_cpu[0].boot_mhz==1416&&arm_cpu[7].boot_mhz==2208);
    pair[1]=cpu_to_fdt32(2);
    assert(!fdt_setprop_inplace(dt,n,"clocks",pair,sizeof pair));
    memset(arm_cpu,0,sizeof arm_cpu);
    scmi_calls=0;hw.psci=saved;
    puts("PASS RK3588 CPU identity, three boot rates, malformed SCMI, mismatched siblings and cached reads");
}
