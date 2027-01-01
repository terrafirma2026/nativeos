// Samsung HDPTX combo PHY. A retained TMDS clock needs no writes.
// Only take reset control on an unused HDMI path with a 24 MHz source.
static uintptr_t hdptx[2];
static unsigned hdptx_resets;
static uintptr_t hdptx_grf(unsigned i){return 0xfd5e0000+i*0x4000;}
static uintptr_t hdptx_reset(unsigned i){return rk.cru+0x30a0c+4*i;}
static unsigned hdptx_init(unsigned i){return i?0x8000:0x800;}
static unsigned hdptx_common(unsigned i){return i?1:0x1000;}
static void hdptx_discover(const void *dt,int n,unsigned i){
    hdptx[i]=0;
    hdptx_resets&=~(1u<<i);
    const fdt32_t *phys=dt_cells(dt,n,"phys",1);
    if(!phys)return;
    int p=fdt_node_offset_by_phandle(dt,fdt32_to_cpu(*phys));
    if(!rk_window(dt,p,0,0xfed60000+0x10000*i,0x220)||
       fdt_node_check_compatible(dt,p,"rockchip,rk3588-hdptx-phy"))return;
    int grf=fdt_node_offset_by_phandle(dt,prop(dt,p,"rockchip,grf"));
    const fdt32_t *clk=dt_cells(dt,p,"clocks",4);
    if(!clk||!rk_clock_source(clk[0])||clk[0]!=clk[2]||fdt32_to_cpu(clk[1])!=672||
       fdt32_to_cpu(clk[3])!=596+i||!rk_window(dt,grf,0,hdptx_grf(i),0x84))return;
    hdptx[i]=0xfed60000+0x10000*i;
    if(!rk_window(dt,p,0,hdptx[i],0x1884))return;
    static const char *const names[]={"apb","init","cmn","lane"};
    int len;
    const fdt32_t *rst=fdt_getprop(dt,p,"resets",&len);
    if(!rst||len%8)return;
    for(unsigned j=0;j<4;j++){
        int k=fdt_stringlist_search(dt,p,"reset-names",names[j]);
        if(k<0||k>=len/8||rst[2*k]!=clk[0]||
           fdt32_to_cpu(rst[2*k+1])!=(j?610+3*i+j:538+i))return;
    }
    hdptx_resets|=1u<<i;
}
static int hdptx_ref(unsigned i){
    return hdptx[i]&&rk.cru_size>=0x30a14&&rk_clocks(1,2)&&
        !(read32(rk.cru+0xb20)&(i?0x8000:0x5000))&&
        !(i&&(read32(rk.cru+0xb24)&2))&&!(read32(rk.cru+0x30810)&128)&&
        !(read32(rk.cru+0x30338)&0x7e00);
}
static unsigned hdptx_hz(unsigned i){
    uintptr_t b=hdptx[i],grf=hdptx_grf(i);
    unsigned apb=32u<<i;
    if(!hdptx_ref(i)||!rk_clocks(72,apb)||(read32(rk.cru+0xb20)&apb)||
       (read32(rk.cru+0x30a0c)&hdptx_init(i))||
       (read32(hdptx_reset(i))&(3*hdptx_common(i))))return 0;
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

// RGB8, 1:10 TMDS. The 2.97 GHz VCO drives all three pixel rates.
static int hdptx_available(unsigned i){
    return (hdptx_resets&(1u<<i))&&hdptx_ref(i)&&
        !(read32(hdptx_grf(i))&0x8e1)&&!(read32(hdptx_grf(i)+128)&15);
}
static int hdptx_rate(unsigned khz){
    return khz==74250||khz==148500||khz==297000;
}
static void hdptx_pll(uintptr_t b,unsigned khz){
    // Consecutive low bytes of the common analogue registers. Skip all
    // holes, reserved words and non-TMDS fields, even while in reset.
    static const uint8_t trim[]={
        0x08,46, 0,12,0x83,6,32,0xb8,15,15, 4,1,0x26,0x22,0x24,0x77,8,32,
                 4,0x48,1,0,1,0x64,0x14,0, 0,0,0x11,0,0,0x53,0,0,
                 1,1,0,0,0,0,4,0, 32,0x30,11,0x23,0,0,
        0x38,25, 0,0,0,0,0x80,0x40,12,0x83, 6,32,0x78,0,0x46,0x24,0xdd,0,
                 0x11,0xfa,8,0,1,0x64,0x34,0,0,
        0x5c,4, 0x25,12,0x4f,1, 0x6b,1,4,
        0x73,7, 0x30,4,32,0x30,8,12,0,
        0x7b,13, 0,0,0,0,0,0,1,4,0x24,32,3,1,4,
        0x89,11, 0,0x55,0x25,0x2c,0x22,0x14,32,0,0,0,0,
        0x95,1,0, 0x97,1,2, 0x99,3,4,0x11,0
    };
    for(unsigned k=0;k<sizeof trim;){
        unsigned reg=trim[k++],count=trim[k++];
        while(count--)write32(b+4*reg++,trim[k++]);
    }
    unsigned div=(594000/khz-1)<<4,positive=khz==148500;
    write32(b+4*0x51,positive?123:124);
    write32(b+4*0x55,positive?123:124);
    write32(b+4*0x59,0x11);
    write32(b+4*0x5a,div);
    write32(b+4*0x60,positive?4:62);
    write32(b+4*0x64,(read32(b+4*0x64)&0xf7)|(positive?0:8));
    write32(b+4*0x65,positive?3:16);
    write32(b+4*0x69,(read32(b+4*0x69)&0xf8)|5);
    write32(b+4*0x6c,positive?5:0);
    write32(b+4*0x70,positive?16:1);
    write32(b+4*0x86,div|1);
}
static void hdptx_lanes(uintptr_t b){
    static const uint8_t top[]={6,7,0xc1,0xf0,0x7c,0x1f,7};
    static const uint8_t lane[][2]={
        {3,12},{7,32},{10,0x17},{11,0x77},{12,0x77},{13,0x77},{14,0x38},
        {16,3},{17,15},{22,2},{27,1},{31,0x15},{32,0xa0},
        {18,0},{3,0x2f},{5,3},{6,0x1c}
    };
    for(unsigned j=0;j<4;j++)write32(b+4*(0x114+j),0);
    for(unsigned j=0;j<sizeof top;j++)write32(b+4*(0x200+j),top[j]);
    for(unsigned j=0;j<4;j++){
        uintptr_t l=b+4*(0x300+256*j);
        for(unsigned k=0;k<sizeof lane/sizeof *lane;k++)write32(l+4*lane[k][0],lane[k][1]);
        write32(l+4*0x1e,j==3?10:2); // Clock lane has a different termination.
    }
}

enum { PHY_OFF, PHY_APB, PHY_BIAS, PHY_INIT, PHY_PLL, PHY_CLOCK, PHY_LANES };
typedef struct {
    uint16_t apb,init,lanes,gate;
    unsigned phase;
} Hdptx;
static void hdptx_stop(unsigned i,Hdptx *p){
    if(!p->phase)return;
    unsigned mask=3*hdptx_common(i);
    if(p->phase>=PHY_LANES)write32(hdptx[i]+4*0x207,0);
    if(p->phase>=PHY_BIAS){
        rk_bits(hdptx_reset(i),mask,mask);
        rk_bits(hdptx_grf(i),0xe0,0);
        rk_bits(rk.cru+0x30a0c,hdptx_init(i),p->init);
        rk_bits(hdptx_reset(i),mask,p->lanes);
    }
    rk_bits(rk.cru+0xb20,32u<<i,p->apb);
    rk_regate(72,p->gate);
    p->phase=PHY_OFF;
}
// Each transition has one settling deadline, measured from its own write.
// Zero ends the sequence. The caller validates the actual link frequency.
static unsigned hdptx_step(unsigned i,Hdptx *p,unsigned khz){
    uintptr_t g=hdptx_grf(i),reset=hdptx_reset(i);
    unsigned apb=32u<<i,init=hdptx_init(i),cmn=hdptx_common(i);
    switch(p->phase){
    case PHY_OFF:
        if(!hdptx_available(i))return 0;
        p->apb=read32(rk.cru+0xb20)&apb;
        p->init=read32(rk.cru+0x30a0c)&init;
        p->lanes=read32(reset)&(3*cmn);
        p->gate=rk_ungate(72,apb);
        rk_bits(rk.cru+0xb20,apb,apb);
        p->phase=PHY_APB;
        return 20;
    case PHY_APB:
        rk_bits(rk.cru+0xb20,apb,0);
        if(!rk_clocks(72,apb)||(read32(rk.cru+0xb20)&apb))return 0;
        rk_bits(reset,3*cmn,3*cmn);
        rk_bits(rk.cru+0x30a0c,init,init);
        hdptx_pll(hdptx[i],khz);
        rk_bits(g,0x60,0x60);
        p->phase=PHY_BIAS;
        return 10;
    case PHY_BIAS:
        rk_bits(rk.cru+0x30a0c,init,0);
        p->phase=PHY_INIT;
        return 10;
    case PHY_INIT:
        rk_bits(g,128,128);
        p->phase=PHY_PLL;
        return 10;
    case PHY_PLL:
        rk_bits(reset,cmn,0);
        p->phase=PHY_CLOCK;
        return 400;
    case PHY_CLOCK:
        if(!(read32(g+128)&4))return 0;
        hdptx_lanes(hdptx[i]);
        rk_bits(reset,2*cmn,0);
        write32(hdptx[i]+4*0x207,15);
        p->phase=PHY_LANES;
        return 5000;
    default:return 0;
    }
}
