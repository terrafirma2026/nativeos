// I2S5/6 -> DesignWare HDMI QP. Only touch the audio packet path.
// Require an active RGB8 TMDS link with an integral kHz clock. N = 6144
// makes CTS the actual TMDS clock in kHz for 48 kHz stereo.
enum { HDMI_PACKETS=0x8106 };
static const uint16_t qp_audio_regs[]={0x820,0xe20,0xe40,0xe44,0xe60,0xe64,0xc20,0xc24,0xc28,0xc2c};
static struct {
    uint32_t saved[sizeof qp_audio_regs/sizeof *qp_audio_regs];
    unsigned disable,dvi,active;
    uintptr_t frac;
} hat;
static inline unsigned hdmi_out(void){return au.route-BOARD_HDMI_ROUTE;}
static inline int hdmi_tx_live(unsigned i){
    return arm_ports[i].present&&arm_ports[i].mode.pixels&&ddc[i].pcm48&&
           arm_ports[i].sink&&arm_ports[i].sink==hai.sink;
}
static void hdmi_tx_close(unsigned i){
    uintptr_t b=ddc[i].base;
    if(hat.active){
        write32(b+0xaa8,read32(b+0xaa8)&~HDMI_PACKETS);
        write32(b+0x44,read32(b+0x44)|1024);
        write32(b+0x82c,1);
        for(unsigned j=0;j<sizeof qp_audio_regs/sizeof *qp_audio_regs;j++)
            write32(b+qp_audio_regs[j],hat.saved[j]);
        write32(b+0x44,(read32(b+0x44)&~1024u)|hat.disable);
        if(hat.dvi)write32(b+0x968,read32(b+0x968)|16);
        hat.active=0;
    }
    if(hat.frac){
        unsigned gate=256u<<(7*i);
        rk_bits(rk.cru+0x8f8,gate,gate);
        write32(hat.frac,hai.frac);
        hat.frac=0;
    }
}
static int hdmi_tx_open(unsigned i){
    uintptr_t b=ddc[i].base,g=rk.cru+0x8f8,src=rk.cru+0x530+16*i;
    if(!hdmi_tx_live(i)||!hdmi_clocks(i?0:0x800,i?0x84:1)||
       !rk_clocks(60,i?0:0x800)||!rk_clocks(61,i?0x84:1)||
       (read32(b+0x968)&1)||(read32(b+0xaa8)&HDMI_PACKETS))return 0;
    unsigned rate=hdptx_hz(i);
    if(rate<25000000||rate>340000000||rate%1000)return 0;
    unsigned shift=i?3:5,gate=256u<<(7*i);
    RkPinChange *c=&hai.clocks;
    if(!hdmi_dma_open(i)||!rk_field(c,g,gate,gate)||
       !rk_field(c,src,63u<<shift,3u<<shift))goto fail;
    // GPLL / 4 * 256 / 12375 = 6.144 MHz. Two MCLK ticks per BCLK.
    hat.frac=src+4;
    hai.frac=read32(hat.frac);
    unsigned frac=(256u<<16)|12375;
    write32(hat.frac,frac);
    if(read32(hat.frac)!=frac||!rk_field(c,src+8,3,1)||!rk_field(c,g,7u<<(6+7*i),0)||
       !rk_field(c,0xfd5a800c+i*12,8192,8192)||!hdmi_dma_route())goto fail;
    for(unsigned j=0;j<sizeof qp_audio_regs/sizeof *qp_audio_regs;j++)
        hat.saved[j]=read32(b+qp_audio_regs[j]);
    hat.disable=read32(b+0x44)&1024;
    // Cold scanout starts in DVI mode. Packet transmission needs HDMI.
    hat.dvi=read32(b+0x968)&16;
    if(hat.dvi)write32(b+0x968,read32(b+0x968)&~16u);
    hat.active=1;
    write32(b+0x40,1024);
    write32(b+0x82c,1);
    write32(b+0x820,(hat.saved[0]&~0x070010f7u)|0x15); // I2S lane 0, internal IEC status
    write32(b+0xe20,hat.saved[1]|0x1001);
    write32(b+0xe40,(hat.saved[2]&~0xfffffu)|6144);
    write32(b+0xe44,(hat.saved[3]&~0xfffff2u)|((rate/1000)<<4)|2);
    write32(b+0xe60,0);
    write32(b+0xe64,0xd202); // consumer LPCM, 48 kHz, 16 bits
    write32(b+0xc20,0x0a0100); // Audio InfoFrame version 1, 10 bytes
    write32(b+0xc24,0x0170); // checksum + two channels, format from stream
    write32(b+0xc28,0);
    write32(b+0xc2c,0);
    write32(b+0x44,read32(b+0x44)&~1024u);
    write32(b+0xaa8,read32(b+0xaa8)|HDMI_PACKETS);
    return 1;
fail:
    hdmi_tx_close(i);
    hdmi_audio_restore();
    return 0;
}
