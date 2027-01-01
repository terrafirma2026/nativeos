// A retained TMDS link can clock a stopped VOP2 port. Measure the
// configured ROPLL from its dividers without disturbing either transmitter.
static uintptr_t hdptx[2];
static void hdptx_discover(const void *dt,int n,unsigned i){
    const fdt32_t *phys=rk_cells(dt,n,"phys",1);
    if(!phys)return;
    int p=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(*phys));
    if(!rk_window(dt,p,0,0xfed60000+0x10000*i,0x220)||
       fdt_node_check_compatible(dt,p,"rockchip,rk3588-hdptx-phy"))return;
    int grf=fdt_node_offset_by_phandle(dt,prop(dt,p,"rockchip,grf"));
    const fdt32_t *clk=rk_cells(dt,p,"clocks",4);
    if(clk&&rk_clock_source(clk[0])&&clk[0]==clk[2]&&fdt32_to_cpu(clk[1])==672&&
       fdt32_to_cpu(clk[3])==596+i&&rk_window(dt,grf,0,0xfd5e0000+0x4000*i,0x84))
        hdptx[i]=0xfed60000+0x10000*i;
}
static unsigned hdptx_hz(unsigned i){
    uintptr_t b=hdptx[i],grf=0xfd5e0000+i*0x4000;
    unsigned apb=32u<<i;
    if(!b||rk.cru_size<0x30a14||!rk_clocks(1,2)||!rk_clocks(72,apb)||
       (read32(rk.cru+0xb20)&(apb|(i?0:0x4000)))||
       (i&&(read32(rk.cru+0xb24)&2))||(read32(rk.cru+0x30810)&128)||
       (read32(rk.cru+0x30338)&0x7e00)||
       (read32(rk.cru+0x30a0c)&(i?0x8000:0x3800))||
       (i&&(read32(rk.cru+0x30a10)&3)))return 0;
    // Require the powered HDMI PHY, locked clock and active lanes.
    if((read32(grf)&0x8e1)!=0xe0||(read32(grf+128)&14)!=14)return 0;
    unsigned pcg=read32(b+4*0x86)&255;
    if((pcg&15)!=1||(read32(b+4*8)&16)||(read32(b+4*0x87)&8)||
       (read32(b+4*0x59)&255)!=0x11)return 0; // RGB8 TMDS, unity reference dividers
    uint64_t rate=24000000ull*(read32(b+4*0x51)&255);
    if(read32(b+4*0x5e)&64){
        unsigned den=read32(b+4*0x60)&255,num=read32(b+4*0x65)&255;
        unsigned scale=read32(b+4*0x70)&255,sub=read32(b+4*0x6c)&255;
        unsigned steps=scale*(3+(read32(b+4*0x69)&7));
        if(!den||steps<=sub)return 0;
        uint64_t frac=rate*scale*num/(16*den*(steps-sub));
        if(frac>=rate)return 0;
        rate=(read32(b+4*0x64)&8)?rate-frac:rate+frac;
    }
    unsigned divider=5*(1+(pcg>>4));
    return (unsigned)((rate+divider/2)/divider);
}
