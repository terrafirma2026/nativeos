// RK3588 shared VOP2 mixer. One eSmart per HDMI output, all unused
// layers parked on VP3. Change the global split only with every VP idle.
enum { VOP_PORTS=0xf4ff7810u, VOP_LAYERS=0x76541032u };
enum { VOP_PIXELS=1, VOP_SPLIT, VOP_LAYER };
static int vop_unused(void){
    uintptr_t b=vop.base;
    if((read32(b+0x28)&0x3ff)||(read32(b)&15)||(read32(b+0x40)&1))return 0;
    unsigned off=read32(b+0x34);
    for(unsigned j=0;j<4;j++){
        if(!(read32(b+0xc00+256*j)&0x80000000))return 0;
        uintptr_t cluster=b+0x1000+512*j;
        if(!(off&(1u<<j))&&((read32(cluster)|read32(cluster+0x100))&1))return 0;
        if(off&128)continue;
        for(unsigned r=0;r<4;r++)
            if(read32(b+0x1810+512*j+48*r)&1)return 0;
    }
    return 1;
}
// Only the local VOP leaf gates and eSmart island are ours. Never
// change shared roots, reset a bus master or take over a live output.
static int vop_wake(unsigned i){
    if(!(vop.wired&(1u<<i))||!vop_root()||!rk_clocks(53,256)||
       (read32(rk.cru+0xad4)&0x308)||(read32(rk.cru+0xad0)&128))return 0;
    unsigned gate=rk_ungate(52,0x308);
    if(!rk_clocks(52,8)||!vop_direct()||!vop_unused())goto fail;
    for(unsigned n=0;n<6;n++)if(read32(vop.base+0x80+16*n)&65535)goto fail;
    unsigned pd=read32(vop.base+0x34);
    if(pd&128){
        write32(vop.base+0x34,pd&~128u);
        if(read32(vop.base+0x34)&128)goto fail;
    }
    vop.wake=0;
    return 1;
fail:
    rk_regate(52,gate);
    return 0;
}
static int vop_split_ready(void){
    return read32(vop.base+0x608)==VOP_PORTS&&read32(vop.base+0x604)==VOP_LAYERS;
}
static uintptr_t vop_target(unsigned i,int connect){
    uintptr_t p;
    if(!connect){
        if(!vop_route(i))return 0;
        p=vop_idle_plane(i);
    }else{
        if(!(vop.wired&(1u<<i))||!rk_clocks(52,8)||
           (read32(rk.cru+0xad0)&128)||(read32(rk.cru+0xad4)&8))return 0;
        p=vop.base+0x1800+512*i;
        if(vop.owned){
            // A later plug may use its reserved slot, never move its sibling.
            if((read32(vop.base+0x28)&0x3ff)!=vop.owned||
               (vop.owned&(8u<<(2*i)))||!vop_split_ready()||vop_idle_plane(i)!=p)return 0;
        }else if(!vop.owner||vop.owner==i+1){
            if(!vop_unused())return 0;
        }
        if((read32(p)&3)||((read32(p+4)|read32(p+0xd0))>>31))return 0;
    }
    return vop_idle(i,p)?p:0;
}
// Select the locked HDPTX pixel source before opening the DCLK gate.
// Keep unrelated clock selectors, polarity bits and routes intact.
static int vop_clock(unsigned i,int connect){
    unsigned gate=52+i,pixel=vop_dclk(i);
    if(!connect){
        rk_ungate(gate,pixel);
        return rk_clocks(gate,pixel);
    }
    unsigned shift=7+2*i,sel=(i+1)<<shift,mask=3u<<shift,pin=2u<<(3*i);
    uintptr_t clk=rk.cru+0x4c0,bus=rk.cru+0x800+4*gate;
    unsigned old=read32(clk)&mask,keep=read32(vop.grf+8)&pin;
    int running=rk_clocks(gate,pixel);
    if(old!=sel){
        if(running)rk_bits(bus,pixel,pixel);
        if(rk_clocks(gate,pixel))return 0;
        rk_bits(clk,mask,sel);
    }
    rk_bits(vop.grf+8,pin,pin);
    if((read32(clk)&mask)==sel&&(read32(vop.grf+8)&pin)){
        rk_ungate(gate,pixel);
        if(rk_clocks(gate,pixel))return 1;
    }
    rk_bits(vop.grf+8,pin,keep);
    if(old!=sel)rk_bits(clk,mask,old);
    if(running)rk_ungate(gate,pixel);
    return 0;
}
static void vop_output(unsigned i,VopStart *s){
    uintptr_t b=vop.base;
    unsigned shift=16+2*i,div=16+4*i;
    write32(b+0x2c,(read32(b+0x2c)&~(7u<<div))|(6u<<div));
    write32(b+0x28,(read32(b+0x28)&~(3u<<shift))|(i<<shift)|(8u<<(2*i)));
    write32(b+0x30,read32(b+0x30)|(1u<<28));
    if(vop.owned)return;
    // Latch the shared port split on a blank frame before selecting
    // layers. No memory fetch can start until both updates are observed.
    write32(b+8,read32(b+8)&~(1u<<31));
    write32(b+0x600,(read32(b+0x600)&~0xd0000003u)|(i<<30));
    write32(b+0x6f8,(read32(b+0x6f8)&0xffff0000)|0x1717);
    write32(b+0x608,VOP_PORTS);
    s->frame=VOP_SPLIT;
}
