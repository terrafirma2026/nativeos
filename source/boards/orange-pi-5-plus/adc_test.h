// Model the level comparators in the ADC clock domain. Only the
// enabled comparator can signal the GIC, including while a key is held.
static int adc_level(unsigned channel,unsigned raw,unsigned samples){
    unsigned bit=1u<<channel;
    assert(adc_route&&analog[0]==64&&(analog[SAR_AUTO/4]&bit));
    analog[0x120/4+channel]=raw;
    if(samples<analog[0x94/4])return 0;
    if((analog[SAR_HIGH/4]&bit)&&raw>analog[0x14/4+channel])analog[SAR_HIT_H/4]|=bit;
    if((analog[SAR_LOW/4]&bit)&&raw<analog[0x54/4+channel])analog[SAR_HIT_L/4]|=bit;
    return !!(analog[SAR_HIT_H/4]|analog[SAR_HIT_L/4]);
}
static void adc_clean(void){
    memset(&sar,0,sizeof sar);memset(analog,0,sizeof analog);
    analog[0x10c/4]=2;
    adc_access=adc_writes=adc_route=0;
    cru[0x82c/4]=0xc040;cru[0x3a0/4]=0x8025;cru[0xa2c/4]=1;
    arm_count=0;
}
static void check_adc(void *dt){
    unsigned count=arm_count;
    uint64_t time=now,freq=hz;
    uint32_t saved[sizeof cru/4];memcpy(saved,cru,sizeof cru);
    unsigned char msg[384]={0};
    rk_resources(dt);
    assert(lab_board_command("sensors",7,1)==7);
    int n=fdt_path_offset(dt,"/adc-keys-1"),key=fdt_subnode_offset(dt,n,"button-recovery");
    assert(n>=0&&key>=0);
    unsigned press=prop(dt,key,"press-threshold-microvolt");
    assert(!fdt_setprop_inplace_u32(dt,key,"press-threshold-microvolt",1800000));
    memset(cru,0,sizeof cru);adc_clean();
    now=100;hz=24000000;
    sar_attach(dt);
    assert(sar.channels==1&&adc_route);
    assert(!fdt_setprop_inplace_u32(dt,key,"press-threshold-microvolt",press));
    for(unsigned i=0;i<12;i++){
        adc_clean();
        switch(i){
        case 0:cru[0x804/4]=2;break;
        case 1:cru[0xa2c/4]|=0x4000;break;
        case 2:analog[0x10c/4]=1;break;
        case 3:analog[SAR_AUTO/4]=4;break;
        case 4:analog[0x104/4]=1;break;
        case 5:analog[SAR_LOW/4]=2;break;
        case 6:analog[SAR_HIT_H/4]=1;break;
        case 7:route_fail=1;break;
        case 8:drop_pad=0xfd7c03a0;break;
        case 9:drop_pad=0xfd7c082c;break;
        case 10:drop_pad=0xfd7c0a2c;break;
        case 11:arm_count=ARM_DEVICES;break;
        }
        sar_attach(dt);
        assert(!sar.base&&!sar.due&&!adc_route&&!adc_writes&&!sar_irq(430));
        if(i<2||i==11)assert(!adc_access);
        assert(cru[0x82c/4]==0xc040&&cru[0x3a0/4]==0x8025);
        cru[0x804/4]=route_fail=drop_pad=0;
    }
    adc_clean();sar_attach(dt);
    assert(sar.channels==3&&sar.due==now+240&&adc_route&&arm_count==1);
    assert((cru[0xa2c/4]&0x4000)&&!adc_writes&&!sar_irq(430));
    now=sar.due-1;sar_start();assert(!adc_writes);
    now++;drop_pad=0xfec10014;sar_start();drop_pad=0;
    assert(!adc_route&&!sar.base&&!analog[0]&&!arm_device[0].driver);
    assert(cru[0x82c/4]==0xc040&&cru[0x3a0/4]==0x8025&&cru[0xa2c/4]==1);
    static const unsigned fault[]={0xfd7c0a2c,0xfec10098,0xfec1009c,0xfec10160,0xfec10000};
    for(unsigned i=0;i<sizeof fault/sizeof *fault;i++){
        adc_clean();sar_attach(dt);
        now=sar.due;drop_pad=fault[i];sar_start();drop_pad=0;
        assert(!sar.base&&!sar.due&&!adc_route&&!arm_device[0].driver);
        assert(!analog[SAR_AUTO/4]&&!analog[SAR_HIGH/4]&&!analog[SAR_LOW/4]);
        assert(cru[0x82c/4]==0xc040&&cru[0x3a0/4]==0x8025);
    }
    adc_clean();sar_attach(dt);
    now=sar.due;sar_start();
    assert(!sar.due&&sar.base&&arm_device[0].driver&&adc_route&&!sar_irq(431));
    assert(cru[0x82c/4]==64&&cru[0x3a0/4]==0xc5e5&&cru[0xa2c/4]==1);
    assert(analog[SAR_AUTO/4]==3&&analog[SAR_HIGH/4]==3&&analog[SAR_LOW/4]==3);
    assert(analog[0x94/4]==200&&analog[0x54/4]>1300&&analog[0x14/4]<2800);
    analog[SAR_HIT_H/4]=analog[SAR_HIT_L/4]=1;
    analog[0x120/4]=2000;
    assert(sar_irq(430)&&!sar.known&&analog[SAR_HIGH/4]==3&&analog[SAR_LOW/4]==3);
    assert(!adc_level(0,0,199)&&!adc_level(1,2000,300));
    assert(adc_level(0,0,200)&&adc_level(1,4095,200)&&sar_irq(430));
    assert(sar.known==3&&sar.down==1&&!sar.key[0].presses&&!sar.key[1].presses);
    assert(analog[SAR_HIGH/4]==1&&analog[SAR_LOW/4]==2);
    for(unsigned i=0;i<2048;i++){
        unsigned raw=i&1?0:4095;
        assert(adc_level(0,raw,220)&&adc_level(1,4095-raw,220));
        assert(sar_irq(430)&&sar.down==(i&1?1:2));
        assert(!adc_level(0,raw,1000000)&&!adc_level(1,4095-raw,1000000));
    }
    assert(sar.key[0].presses==1024&&sar.key[1].presses==1024);
    analog[SAR_HIT_H/4]=analog[SAR_HIT_L/4]=1;
    analog[0x120/4]=3000;
    assert(sar_irq(430)&&!sar.down&&sar.key[0].presses==1024);
    assert(adc_level(1,10,220)&&sar_irq(430));
    unsigned access=adc_access,writes=adc_writes;
    unsigned size=board_sensor_report(msg,sizeof msg);
    assert(size<sizeof msg&&strstr((char *)msg,"Mask ROM up | presses 1024"));
    assert(strstr((char *)msg,"Recovery down | presses 1025"));
    assert(board_sensor_report(msg,5)==5&&adc_access==access&&adc_writes==writes);
    adc_clean();
    arm_count=count;now=time;hz=freq;memcpy(cru,saved,sizeof cru);
    puts("PASS SARADC wiring, reset, paired comparator IRQs, 2048 transitions, held keys and sensors");
}
