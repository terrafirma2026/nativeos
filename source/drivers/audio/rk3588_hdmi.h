// RK3588 HDMI RX -> I2S7 (clock consumer) -> PL330 DMAC2 request 21.
// Firmware must expose the complete route. No GPIO or codec mux is shared.
enum { SA7=BOARD_HDMI_I2S, DMAC2=0xfed10000u, HDMI_RX_REQ=21, HDMI_AUDIO_EN=512 };
static struct {
    Pl330 dma;
    RkPinChange clocks;
    unsigned slot,frac,den,previous;
    uint8_t *fenced;
} hai;
static void hdmi_audio_attach(const void *dt){
    int s=fdt_path_offset(dt,"/i2s@fddf8000"),d=fdt_path_offset(dt,"/dma-controller@fed10000");
    int h=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-hdmirx-ctrler");
    if(!rx.base||!rk_window(dt,s,0,SA7,0x3c)||!rk_window(dt,d,0,DMAC2,0x1000)||
       fdt_node_check_compatible(dt,s,"rockchip,rk3588-i2s-tdm")||
       fdt_node_check_compatible(dt,d,"arm,pl330")||!rk_domain(dt,s,RK_VO1)||
       arm_count+2>ARM_DEVICES)return;
    hai.slot=arm_count;
    device("HDMI audio DMA",DMAC2,0x080100,spi(dt,d),NULL);
    device("HDMI input audio",SA7,0x040100,spi(dt,s),NULL);
    const fdt32_t *map=rk_cells(dt,s,"dmas",2),*dc=rk_cells(dt,d,"clocks",2);
    const fdt32_t *c=rk_cells(dt,s,"clocks",6),*hc=rk_cells(dt,h,"clocks",14);
    if(!map||!dc||!c||!hc||!rk_clock_source(dc[0])||fdt32_to_cpu(dc[1])!=112||
       !rk_clock_source(hc[2])||fdt32_to_cpu(hc[3])!=526||
       !rk_clock_source(c[0])||c[2]!=c[0]||c[4]!=c[0]||c[1]!=c[3]||
       fdt32_to_cpu(c[1])!=555||fdt32_to_cpu(c[5])!=551||
       fdt_node_offset_by_phandle(dt,fdt32_to_cpu(map[0]))!=d||fdt32_to_cpu(map[1])!=HDMI_RX_REQ||
       !match(dt,s,"dma-names","rx")||spi_at(dt,d,0)!=122||spi_at(dt,d,1)!=123||spi(dt,s)!=219||
       !fdt_getprop(dt,d,"arm,pl330-periph-burst",NULL)||fdt_getprop(dt,d,"iommus",NULL)||
       fdt_getprop(dt,d,"dma-ranges",NULL))return;
    rx.audio=1;
    arm_device[hai.slot].driver="PL330";
    arm_device[hai.slot+1].driver="I2S7 / HDMI RX";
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
       (rx_read(0x24)&HDMI_AUDIO_EN)||(rx_read(0x480)&2)||rk_pll_hz(0)!=1188000000||
       !rk_clocks(10,1)||(read32(b+0xa28)&128)||(read32(b+0xaf0)&9))return 0;
    RkPinChange *c=&hai.clocks;
    if(!rk_field(c,b+0x828,128,0)||!rk_field(c,b+0x8f0,1,0)||
       !pl330_open(&hai.dma,DMAC2)||!(hai.dma.requests&(1u<<HDMI_RX_REQ))||
       (read32(SA7+0x1c)&3)||(read32(SA7+0x10)&0x01000100)||
       (read32(SA7+0x14)&0x30003)||(read32(SA7+0x2c)&63))goto fail;
    // Receiver supplies SCLK and LRCK. I2S7 only needs a local module clock.
    // GPLL / 4 * 1024 / 49500 = 128 * 48000 Hz. Leave shared PLLs alone.
    if(!rk_field(c,b+0x8f0,8,8)||!rk_field(c,b+0x50c,3,3)||
       !rk_field(c,b+0x8f0,8,0)||!rk_field(c,b+0x8f4,0x4000,0x4000)||
       !rk_field(c,b+0x528,0x1ff,3))goto fail;
    hai.frac=read32(b+0x52c);
    if(!hdmi_fraction(49500)||!rk_field(c,b+0x530,1,1)||!rk_field(c,b+0x8f4,0x7000,0)||
       !gic_route(122,1))goto fail;
    if(!gic_route(123,1))goto event;
    if(!gic_route(219,1))goto abort;
    hai.previous=512;
    rx_write(0x464,1);
    au.phase=AU_SETTLE;
    au.due=channel_deadline(arm_ticks(),(hz+4999)/5000);
    return 1;
abort:
    gic_route(123,0);
event:
    gic_route(122,0);
fail:
    hdmi_audio_restore();
    return 0;
}
