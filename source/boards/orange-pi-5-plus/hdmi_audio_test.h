static void hdmi_audio_begin(void){
    assert(board_audio_buffer(1,BOARD_HDMI_ROUTE)&&board_audio_start());
    assert(au.phase==AU_SETTLE&&input[0x464/4]==1&&digital_routes==7);
    assert(au.due==now+200);
    now=au.due-1;audio_step();assert(au.phase==AU_SETTLE);
    now++;audio_step();
    assert(au.phase==AU_RUN&&sai7[7]==2&&sai7[4]==0x010f0000&&dma2[8]&&dma2[64]==7);
    assert(input[0x464/4]==0&&(input[0x24/4]&512)&&(input[0x480/4]&2));
    assert(au.area[13]==(21<<3)&&cru[0x52c/4]==((1024u<<16)|49500));
    assert(!board_audio_buffer(1,0)&&!board_audio_buffer(0,0));
}
static void hdmi_audio_ended(void){
    assert(au.phase==AU_OFF&&!dma2[64]&&!sai7[4]&&!sai7[7]&&au.area);
    assert(!(input[0x24/4]&512)&&!(input[0x480/4]&2));
    now=au.due;audio_step();
    assert(!digital_routes&&!au.area&&!au.due&&!hai.dma.base&&au.phase==AU_IDLE);
    assert(cru[0x52c/4]==12345&&cru[0x8f0/4]==15&&cru[0x8f4/4]==0x7000);
}
static void check_hdmi_audio(void *dt){
    unsigned count=arm_count;
    uint64_t saved=now,rate=hz,before=available;
    uint32_t old[sizeof cru/4];memcpy(old,cru,sizeof cru);
    static uint8_t tree[512*1024] __attribute__((aligned(8)));
    assert(!fdt_open_into(dt,tree,sizeof tree));
    int node=fdt_path_offset(tree,"/i2s@fddf8000");
    hdmi_audio_attach(tree);
    assert(node>=0&&!rx.audio&&arm_count==count);
    assert(!fdt_setprop_string(tree,node,"status","okay"));
    int n;
    fdt32_t *map=fdt_getprop_w(tree,node,"dmas",&n);
    assert(map&&n==8);
    map[1]=cpu_to_fdt32(20);
    hdmi_audio_attach(tree);assert(!rx.audio&&arm_count==count+2);
    map[1]=cpu_to_fdt32(21);
    arm_count=count;
    hdmi_audio_attach(tree);
    assert(rx.audio&&arm_count==count+2&&board_audio_inputs()==4&&!board_audio_ready());
    assert(!board_audio_buffer(1,2)&&!board_audio_buffer(0,2));
    rx_edid();
    assert(edid_bytes==256&&edid[126]==1&&edid[128]==2&&edid[135]==0x23&&
           edid[136]==9&&edid[137]==4&&edid[138]==1);
    for(unsigned b=0;b<2;b++){
        unsigned sum=0;
        for(unsigned j=0;j<128;j++)sum+=edid[128*b+j];
        assert(!(sum&255));
    }
    hz=1000000;
    cru[0x280/4]=4;cru[0x1c0/4]=99;cru[0x1c4/4]=2;cru[0x1d8/4]=1<<15;
    cru[0x8f0/4]=15;cru[0x8f4/4]=0x7000;cru[0x52c/4]=12345;cru[0x828/4]=128;
    assert(strstr(board_capture(&(VideoSink){0}),"streaming"));
    for(unsigned i=0;i<7;i++)frame_tick();
    dma2[0xfe0/4]=0x30;dma2[0xfe4/4]=0x13;dma2[0xfe8/4]=0x24;
    dma2[0xe00/4]=0x1f071;dma2[0xe0c/4]=1;dma2[0xe10/4]=1<<21;dma2[0xe14/4]=(15<<20)|3;
    input[0x1104/4]=__builtin_bswap32(74250);
    input[0x1108/4]=__builtin_bswap32(6144<<8);
    input[0x1244/4]=(13<<16)|(17<<8); // 48 kHz, 16 bits, stereo PCM
    assert(hdmi_audio_rate());
    struct {uint32_t *p,mask;} bad[]={
        {input+0x1104/4,input[0x1104/4]},{input+0x1108/4,input[0x1108/4]},
        {input+0x1244/4,2<<8},{input+0x1244/4,2<<12},{input+0x1244/4,2<<16},
        {input+0x1244/4,1<<18},{input+0x1248/4,1},
        {input+0x24/4,512},{sai7+7,2},{dma2+0xe10/4,1<<21},{cru+0xaf0/4,8},
        {cru+0xa28/4,128},{dma2+66,1}
    };
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        *bad[i].p^=bad[i].mask;
        assert(board_audio_buffer(1,2)&&!board_audio_start());board_audio_stop();
        *bad[i].p^=bad[i].mask;
        assert(!digital_routes&&!au.area&&!hai.dma.base&&cru[0x8f0/4]==15);
    }
    drop_pad=0xfd7c052c;
    assert(board_audio_buffer(1,2)&&!board_audio_start());board_audio_stop();drop_pad=0;
    route_fail=1;
    assert(board_audio_buffer(1,2)&&!board_audio_start());board_audio_stop();route_fail=0;
    assert(!digital_routes&&!hai.dma.base&&cru[0x52c/4]==12345&&cru[0x8f4/4]==0x7000);
    hdmi_audio_begin();
    int16_t *data=(int16_t *)(au.area+PL330_PROGRAM);
    memset(data,0,RX_BYTES);data[10]=-32768;data[RX_SAMPLES+1]=16384;
    for(unsigned i=0;i<128;i++){
        frame_tick();frame_tick();rx_dispatch();
        input[0x478/4]=i&1?460:540;
        dma2[0x404/4]=(uintptr_t)data+(i&1?0:RX_BYTES/2);
        dma2[9]=dma2[10]=1;
        assert(audio_irq(122)&&audio_pending());
        for(unsigned n=0;n<RX_SAMPLES;n+=RX_SLICE)audio_step();
        assert(board_audio_result()==2&&board_audio_peak()==(i&1?50:100));
        assert(hai.den==(i&1?49500:49499)&&!audio_pending());
    }
    board_audio_stop();hdmi_audio_ended();
    for(unsigned fault=0;fault<5;fault++){
        hdmi_audio_begin();
        if(!fault){sai7[6]=0x20000;assert(audio_irq(219));}
        if(fault==1)now=au.due;
        if(fault==2||fault==3){
            if(fault==2)input[0x478/4]=1<<25;
            else input[0x1108/4]=__builtin_bswap32(4096<<8);
            dma2[9]=dma2[10]=1;assert(audio_irq(122));
        }
        if(fault==4)board_capture_stop(0);
        audio_step();assert(board_audio_result()<0);hdmi_audio_ended();
        input[0x478/4]=512;input[0x1108/4]=__builtin_bswap32(6144<<8);
    }
    frame_tick();rx_dispatch();assert(!shot.stream&&available==before);
    // A controller abort fences the specific ring, even after video stops.
    assert(strstr(board_capture(&(VideoSink){0}),"streaming"));
    for(unsigned i=0;i<7;i++)frame_tick();
    hdmi_audio_begin();uint8_t *ring=au.area;
    dma2[13]=1;
    assert(audio_irq(123)&&digital_routes==4&&audio_pending());
    audio_step();now=au.due;audio_step();
    assert(!au.area&&hai.fenced==ring&&channel_draining(&hai.dma.channel)&&!rx.audio);
    assert(!digital_routes&&board_audio_result()<0);
    board_capture_stop(0);frame_tick();rx_dispatch();
    assert(available<before&&pages_put((uintptr_t)ring)&&available==before);
    dma2[13]=0;
    rx_edid();assert(edid_bytes==128&&!edid[126]);
    memset(&au,0,sizeof au);memset(&hai,0,sizeof hai);
    arm_count=count;now=saved;hz=rate;memcpy(cru,old,sizeof cru);
    puts("PASS HDMI audio I2S7, 128 DMA periods, EDID, ACR, FIFO drift, stop, xrun and clock restore");
}
