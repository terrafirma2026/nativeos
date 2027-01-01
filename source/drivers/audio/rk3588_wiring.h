// Resolve the analog graph by phandle. HDMI I2S nodes and unrelated
// codecs never acquire these resources, even if node order changes.
static const RkPins i2s_tx={1,1,3,{{19,0},{21,0},{23,0}}};
static const RkPins i2s_mclk={1,1,1,{{18,0}}};
static const RkPins i2s_rx={1,2,1,{{28,0}}};
static int mic_pair(const void *dt,int node,const char *name,const char *left,const char *right){
    const char *key="simple-audio-card,routing";
    int a=fdt_stringlist_search(dt,node,key,left),b=fdt_stringlist_search(dt,node,key,right);
    if(a<0||b<0||((a|b)&1))return 0;
    const char *l=fdt_stringlist_get(dt,node,key,a+1,NULL),*r=fdt_stringlist_get(dt,node,key,b+1,NULL);
    return l&&r&&!strcmp(l,name)&&!strcmp(r,name);
}
static unsigned audio_inputs(const void *dt,int node){
    int sound=fdt_path_offset(dt,"/sound");
    const fdt32_t *resets=rk_cells(dt,node,"resets",4);
    if(!(au.dma.requests&2)||(read32(rk.cru+0xa1c)&0x400)||!resets||
       !rk_clock_source(resets[0])||resets[0]!=resets[2]||
       fdt32_to_cpu(resets[1])!=42||fdt32_to_cpu(resets[3])!=43||
       !fdt_getprop(dt,node,"rockchip,trcm-sync-tx-only",NULL)||
       fdt_stringlist_search(dt,node,"dma-names","rx")!=1||!rk_pins_declared(dt,node,&i2s_rx))return 0;
    return mic_pair(dt,sound,"Onboard Microphone","LINPUT2","RINPUT2")|
          (mic_pair(dt,sound,"Microphone Jack","LINPUT1","RINPUT1")<<1);
}
static int audio_amp(const void *dt,fdt32_t ref,unsigned pin){
    int n=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(ref));
    const fdt32_t *p=rk_cells(dt,n,"enable-gpios",3);
    return p&&enabled_node(dt,n)&&!fdt_node_check_compatible(dt,n,"simple-audio-amplifier")&&
        fdt_node_offset_by_phandle(dt,fdt32_to_cpu(p[0]))==fdt_path_offset(dt,"gpio3")&&
        fdt32_to_cpu(p[1])==pin&&!p[2];
}
static int audio_wired(const void *dt,int node,int bus,int dma){
    int n=fdt_path_offset(dt,"/sound");
    if(!enabled_node(dt,n)||fdt_node_check_compatible(dt,n,"simple-audio-card")||
       !match(dt,n,"simple-audio-card,format","i2s")||prop(dt,n,"simple-audio-card,mclk-fs")!=256)return 0;
    int cpu=fdt_subnode_offset(dt,n,"simple-audio-card,cpu");
    int client=fdt_subnode_offset(dt,n,"simple-audio-card,codec");
    if(cpu<0||client<0||prop(dt,cpu,"sound-dai")!=fdt_get_phandle(dt,node)||
       !fdt_get_phandle(dt,cpu)||prop(dt,n,"simple-audio-card,frame-master")!=fdt_get_phandle(dt,cpu)||
       prop(dt,n,"simple-audio-card,bitclock-master")!=fdt_get_phandle(dt,cpu))return 0;
    int codec=fdt_node_offset_by_phandle(dt,prop(dt,client,"sound-dai"));
    const fdt32_t *pins=rk_cells(dt,n,"simple-audio-card,aux-devs",2);
    const fdt32_t *clk=rk_cells(dt,codec,"clocks",2),*dma_clk=rk_cells(dt,dma,"clocks",2);
    const fdt32_t *clocks=rk_cells(dt,node,"clocks",6),*map=rk_cells(dt,node,"dmas",4);
    int grf=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-sys-grf");
    return rk_window(dt,grf,0,0xfd58c000,0x31c)&&rk_gpio_node(dt,3)&&pins&&
        audio_amp(dt,pins[0],16)&&audio_amp(dt,pins[1],7)&&
        enabled_node(dt,codec)&&fdt_parent_offset(dt,codec)==bus&&
        !fdt_node_check_compatible(dt,codec,"everest,es8388")&&prop(dt,codec,"reg")==ES_ADDR&&
        prop(dt,codec,"assigned-clock-rates")==12288000&&clk&&rk_clock_source(clk[0])&&
        fdt32_to_cpu(clk[1])==49&&dma_clk&&rk_clock_source(dma_clk[0])&&fdt32_to_cpu(dma_clk[1])==110&&
        clocks&&rk_clock_source(clocks[0])&&clocks[0]==clocks[2]&&clocks[0]==clocks[4]&&
        fdt32_to_cpu(clocks[1])==43&&fdt32_to_cpu(clocks[3])==47&&fdt32_to_cpu(clocks[5])==40&&
        map&&map[0]==map[2]&&fdt_node_offset_by_phandle(dt,fdt32_to_cpu(map[0]))==dma&&
        !map[1]&&fdt32_to_cpu(map[3])==1&&fdt_stringlist_search(dt,node,"dma-names","tx")==0&&
        fdt_getprop(dt,dma,"arm,pl330-periph-burst",NULL)&&!fdt_getprop(dt,dma,"iommus",NULL)&&
        !fdt_getprop(dt,dma,"dma-ranges",NULL)&&rk_domain(dt,node,RK_AUDIO)&&
        rk_pins_declared(dt,node,&i2s_tx)&&rk_pins_declared(dt,node,&i2s_mclk);
}
static int audio_idle(void){
    return !(read32(I2S_BASE+0x1c)&3)&&!(read32(I2S_BASE+0x10)&0x01000100)&&
           !(read32(I2S_BASE+0x14)&0x30003)&&!(read32(I2S_BASE+0xc)&63);
}
static void audio_attach(const void *dt){
    int node=fdt_path_offset(dt,"/i2s@fe470000"),dma=fdt_path_offset(dt,"/dma-controller@fea10000");
    if(!rk_window(dt,node,0,I2S_BASE,0x3c)||!rk_window(dt,dma,0,DMA_BASE,0x1000)||
       fdt_node_check_compatible(dt,node,"rockchip,rk3588-i2s-tdm")||
       fdt_node_check_compatible(dt,dma,"arm,pl330")||arm_count+3>ARM_DEVICES)return;
    au.slot=arm_count;
    device("DMA controller",DMA_BASE,0x080100,spi(dt,dma),NULL);
    device("Analog audio",I2S_BASE,0x040100,spi(dt,node),NULL);
    int bus=rk_i2c_discover(dt,&au.bus,7);
    if(bus<0||spi(dt,node)!=212||spi(dt,dma)!=118||spi_at(dt,dma,1)!=119||
       !audio_wired(dt,node,bus,dma)||!rk_powered(RK_AUDIO)||!rk_clocks(10,1)||
       (read32(rk.cru+0xa28)&32)||(read32(rk.cru+0xa1c)&0x91))return;
    unsigned saved=rk_ungate(10,32),hclk=rk_ungate(7,17);
    if(!rk_clocks(10,32)||!rk_clocks(7,17)||!audio_idle()||
       !pl330_open(&au.dma,DMA_BASE)||!(au.dma.requests&1)||!gic_route(118,1))goto fail;
    if(!gic_route(119,1))goto abort;
    if(!gic_route(212,1))goto error;
    au.bus.mhz=rk_i2c_open(dt,bus,&au.bus);
    if(!au.bus.mhz){gic_route(212,0);goto error;}
    au.inputs=audio_inputs(dt,node);
    arm_device[au.slot].driver="PL330";
    arm_device[au.slot+1].driver="I2S0 / ES8388";
    arm_device[au.slot+2].driver="RK3x I2C";
    return;
error:
    gic_route(119,0);
abort:
    gic_route(118,0);
fail:
    au.dma.base=0;
    rk_regate(7,hclk);rk_regate(10,saved);
}
// RX follows the TX frame clock. Keep both clocks at the same rate,
// and leave the receive pin and gates alone for playback-only systems.
static int audio_rx_pins(void){
    if(au.rx_pins)return rk_clocks(7,0x700);
    uintptr_t b=rk.cru;
    if((read32(b+0xa1c)&0x400)||(read32(I2S_BASE+0x2c)&63))return 0;
    RkPinChange c={0};
    if(!rk_pins_apply(&c,&i2s_rx)||!rk_field(&c,b+0x81c,0x400,0x400)||
       !rk_field(&c,b+0x368,0xfc,12))goto fail;
    unsigned frac=read32(b+0x36c);
    write32(b+0x36c,read32(b+0x364));
    if(read32(b+0x36c)!=read32(b+0x364)||!rk_field(&c,b+0x370,3,1)||!rk_field(&c,b+0x81c,0x700,0)){
        write32(b+0x36c,frac);
        goto fail;
    }
    au.rx_pins=1;
    return 1;
fail:
    rk_pins_undo(&c);
    return 0;
}
// Configure only this transmitter. Never retune a shared PLL. The 1188 MHz
// GPLL divided by 4, then multiplied by 512/12375 gives exactly 12.288 MHz.
static int audio_pins(void){
    if(au.pins)return 1;
    if(rk_pll_hz(0)!=1188000000||!rk_gpio_live(3)||rk_mux(3,7)||rk_mux(3,16))return 0;
    unsigned gpio=rk_ungate(17,4);
    RkPinChange c={0};
    uintptr_t a=rk_gpio(3),b=rk.cru;
    if(!rk_clocks(17,4)||((read32(a+16)|read32(a))&128)||((read32(a+20)|read32(a+4))&1)||
       !rk_pins_apply(&c,&i2s_tx)||!rk_pins_apply(&c,&i2s_mclk)||
       !rk_field(&c,a+8,128,128)||!rk_field(&c,a+12,1,1))goto fail;
    unsigned frac=read32(b+0x364);
    if(!rk_field(&c,b+0x81c,0x80,0x80)||!rk_field(&c,b+0x360,0x3f0,0x30))goto fail;
    write32(b+0x364,(512u<<16)|12375);
    if(read32(b+0x364)!=((512u<<16)|12375)||!rk_field(&c,b+0x368,3,1)||
       !rk_field(&c,b+0x370,12,0)||!rk_field(&c,b+0x81c,0xe0,0)||!rk_field(&c,0xfd58c318,1,0)){
        write32(b+0x364,frac);
        goto fail;
    }
    au.pins=1;
    return 1;
fail:
    rk_pins_undo(&c);
    rk_regate(17,gpio);
    return 0;
}
