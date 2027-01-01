// RK3588 HDMI I2S5/6 playback and I2S7 capture share PL330 DMAC2.
// Firmware must expose the complete route. No GPIO or codec mux is shared.
enum { SA7=BOARD_HDMI_I2S, DMAC2=0xfed10000u, HDMI_RX_REQ=21, HDMI_AUDIO_EN=512 };
static struct {
    Pl330 dma;
    RkPinChange clocks;
    unsigned slot,frac,den,previous,outputs,irq,request;
    uintptr_t port;
    uint64_t sink;
    uint8_t *fenced;
} hai;
// The two transmitters and receiver share DMAC2. Bind each enabled
// endpoint independently, with one controller entry and one owner.
static int hdmi_card(const void *dt,unsigned i,int s,int h){
    int n=fdt_path_offset(dt,i?"/hdmi1-sound":"/hdmi0-sound");
    if(n<0||!enabled_node(dt,n)||fdt_node_check_compatible(dt,n,"simple-audio-card")||
       !match(dt,n,"simple-audio-card,format","i2s")||prop(dt,n,"simple-audio-card,mclk-fs")!=128)return 0;
    int cpu=fdt_subnode_offset(dt,n,"simple-audio-card,cpu");
    int codec=fdt_subnode_offset(dt,n,"simple-audio-card,codec");
    return cpu>=0&&codec>=0&&fdt_get_phandle(dt,s)&&fdt_get_phandle(dt,h)&&
        prop(dt,cpu,"sound-dai")==fdt_get_phandle(dt,s)&&prop(dt,codec,"sound-dai")==fdt_get_phandle(dt,h);
}
static void hdmi_audio_attach(const void *dt){
    int d=fdt_path_offset(dt,"/dma-controller@fed10000");
    const fdt32_t *dc=rk_cells(dt,d,"clocks",2);
    if(!dc||!rk_window(dt,d,0,DMAC2,0x1000)||fdt_node_check_compatible(dt,d,"arm,pl330")||
       !rk_clock_source(dc[0])||fdt32_to_cpu(dc[1])!=112||spi_at(dt,d,0)!=122||spi_at(dt,d,1)!=123||
       !fdt_getprop(dt,d,"arm,pl330-periph-burst",NULL)||fdt_getprop(dt,d,"iommus",NULL)||
       fdt_getprop(dt,d,"dma-ranges",NULL))return;
    static const struct {
        const char *path,*codec,*name,*driver;
        unsigned mclk,hclk,irq,request;
    } links[]={
        {"/i2s@fddf0000","/hdmi@fde80000","HDMI OUT 0 audio","I2S5 / HDMI TX",564,565,217,2},
        {"/i2s@fddf4000","/hdmi@fdea0000","HDMI OUT 1 audio","I2S6 / HDMI TX",569,575,218,4},
        {"/i2s@fddf8000",NULL,"HDMI input audio","I2S7 / HDMI RX",555,551,219,HDMI_RX_REQ}
    };
    unsigned start=arm_count;
    for(unsigned i=0;i<3;i++){
        int in=i==2,s=fdt_path_offset(dt,links[i].path);
        uintptr_t port=BOARD_TX_I2S+i*0x4000;
        if((in?!rx.base:!ddc[i].base)||!rk_window(dt,s,0,port,0x3c)||!rk_domain(dt,s,RK_VO1)||
           fdt_node_check_compatible(dt,s,"rockchip,rk3588-i2s-tdm")||
           arm_count+1+(arm_count==start)>ARM_DEVICES)continue;
        if(arm_count==start){
            hai.slot=start;
            device("HDMI audio DMA",DMAC2,0x080100,122,NULL);
        }
        device(links[i].name,port,0x040100,spi(dt,s),NULL);
        int h=in?fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-hdmirx-ctrler"):
                 fdt_path_offset(dt,links[i].codec);
        const fdt32_t *map=rk_cells(dt,s,"dmas",2),*c=rk_cells(dt,s,"clocks",6);
        const fdt32_t *hc=rk_cells(dt,h,"clocks",in?14:12);
        unsigned k=in?2:6;
        if(!map||!c||!hc||!rk_clock_source(hc[k])||fdt32_to_cpu(hc[k+1])!=(in?526:links[i].mclk)||
           !rk_clock_source(c[0])||c[2]!=c[0]||c[4]!=c[0]||c[1]!=c[3]||
           fdt32_to_cpu(c[1])!=links[i].mclk||fdt32_to_cpu(c[5])!=links[i].hclk||
           fdt_node_offset_by_phandle(dt,fdt32_to_cpu(map[0]))!=d||fdt32_to_cpu(map[1])!=links[i].request||
           !match(dt,s,"dma-names",in?"rx":"tx")||spi(dt,s)!=links[i].irq||
           (!in&&(!hdmi_card(dt,i,s,h)||ddc[i].base!=BOARD_TX_CODEC+0x20000*i)))continue;
        if(in)rx.audio=1;else hai.outputs|=1u<<i;
        arm_device[start].driver="PL330";
        arm_device[arm_count-1].driver=links[i].driver;
    }
}
unsigned board_audio_outputs(void){return hai.outputs;}
static int hdmi_dma_open(unsigned i){
    uintptr_t b=rk.cru;
    hai.irq=217+i;hai.request=i==2?HDMI_RX_REQ:2+2*i;
    hai.port=BOARD_TX_I2S+0x4000*i;
    unsigned gate=i==2?60:62+i,mask=i==2?1:i?8:4096;
    unsigned reset=mask|(i==2?8:i?0:256);
    if(rk_pll_hz(0)!=1188000000||!rk_clocks(10,1)||(read32(b+0xa28)&128)||
       (read32(b+0xa00+gate*4)&reset)||(i==1&&(read32(b+0xaf8)&0x8000)))return 0;
    return rk_field(&hai.clocks,b+0x828,128,0)&&rk_field(&hai.clocks,b+0x800+gate*4,mask,0)&&
        pl330_open(&hai.dma,DMAC2)&&(hai.dma.requests&(1u<<hai.request))&&
        !(read32(hai.port+0x1c)&3)&&!(read32(hai.port+0x10)&0x01000100)&&
        !(read32(hai.port+0x14)&0x30003)&&!(read32(hai.port+(i==2?0x2c:12))&63);
}
static int hdmi_dma_route(void){
    if(!gic_route(122,1))return 0;
    if(gic_route(123,1)){
        if(gic_route(hai.irq,1))return 1;
        gic_route(123,0);
    }
    gic_route(122,0);
    return 0;
}
static inline int hdmi_audio_live(void){
    return shot.stream&&shot.sequence&&!shot.stop&&!shot.result&&!rx.event&&rx.phase==RX_VIDEO;
}
static int hdmi_audio_rate(void){
    // Reject explicit compressed formats, multichannel layouts and
    // incompatible sample descriptors. Zero fields defer to the stream.
    rx_read(0x1240);
    unsigned info=rx_read(0x1244),layout=rx_read(0x1248)&255;
    unsigned rate=(info>>18)&7;
    if(layout||((info>>8)&7)>1||((info>>12)&15)>1||
       ((info>>16)&3)>1||(rate&&rate!=3))return 0;
    // Reading the packet header latches the two packed ACR words.
    uint64_t clk=rx_read(0x84)*4000ULL;
    rx_read(0x1100);
    unsigned cts=__builtin_bswap32(rx_read(0x1104))&0xfffff;
    unsigned n=(__builtin_bswap32(rx_read(0x1108))>>8)&0xfffff;
    if(!cts||!n||clk>600000000)return 0;
    uint64_t fs=clk*n/(128*cts);
    return fs>=47760&&fs<=48240;
}
static int hdmi_fraction(unsigned den){
    uint32_t f=(1024u<<16)|den;
    write32(rk.cru+0x52c,f);
    hai.den=den;
    return read32(rk.cru+0x52c)==f;
}
// Once per completed DMA period, track source drift without a polling timer.
static int hdmi_audio_period(void){
    unsigned fifo=rx_read(0x478),level=fifo&65535;
    if((fifo&0x3000000)||!hdmi_audio_rate())return 0;
    unsigned last=hai.previous;
    hai.previous=level;
    if(level>528&&level>last&&hai.den>49450)return hdmi_fraction(hai.den-1);
    if(level<496&&level<last&&hai.den<49550)return hdmi_fraction(hai.den+1);
    return 1;
}
static void hdmi_audio_restore(void){
    if(hai.den){
        rk_bits(rk.cru+0x8f4,0x4000,0x4000);
        write32(rk.cru+0x52c,hai.frac);
        hai.den=0;
    }
    rk_pins_undo(&hai.clocks);
    hai.dma.base=0;
}
static int hdmi_audio_open(void){
    uintptr_t b=rk.cru;
    if(!hdmi_audio_live()||!rx_ready()||!capture_same()||!hdmi_audio_rate()||
       (rx_read(0x24)&HDMI_AUDIO_EN)||(rx_read(0x480)&2))return 0;
    RkPinChange *c=&hai.clocks;
    if(!hdmi_dma_open(2))goto fail;
    // Receiver supplies SCLK and LRCK. I2S7 only needs a local module clock.
    // GPLL / 4 * 1024 / 49500 = 128 * 48000 Hz. Leave shared PLLs alone.
    if(!rk_field(c,b+0x8f0,8,8)||!rk_field(c,b+0x50c,3,3)||
       !rk_field(c,b+0x8f0,8,0)||!rk_field(c,b+0x8f4,0x4000,0x4000)||
       !rk_field(c,b+0x528,0x1ff,3))goto fail;
    hai.frac=read32(b+0x52c);
    if(!hdmi_fraction(49500)||!rk_field(c,b+0x530,1,1)||!rk_field(c,b+0x8f4,0x7000,0)||
       !hdmi_dma_route())goto fail;
    hai.previous=512;
    rx_write(0x464,1);
    au.phase=AU_SETTLE;
    au.due=channel_deadline(arm_ticks(),(hz+4999)/5000);
    return 1;
fail:
    hdmi_audio_restore();
    return 0;
}
