// Native and firmware routes share timing, DMA, frame IRQ and publication.
enum { VOP_FRAME=1u<<5 }; // VP_INT_FS_FIELD
static uintptr_t vop_idle_plane(unsigned i){
    unsigned sel=read32(vop.base+0x608),layers=read32(vop.base+0x604);
    unsigned first=i&&(sel&15)!=8?(sel&15)+1:0;
    if(first>=8||((sel>>(4*i))&15)!=first)return 0;
    unsigned id=(layers>>(first*4))&15;
    if((id&3)<2||id>7)return 0;
    unsigned win=(id&1)+((id&4)>>1);
    if(((sel>>(24+win*2))&3)!=i)return 0;
    for(unsigned j=0;j<8;j++)if(j!=first&&((layers>>(4*j))&15)==id)return 0;
    uintptr_t p=vop.base+0x1800+512*win;
    // A timed-out first frame may still own this buffer in standby.
    VopStart *s=vop.start+i;
    if((read32(p+0x10)&1)&&
       (s->plane!=p||!s->fb.pixels||read32(p+0x14)!=(uintptr_t)s->fb.pixels))return 0;
    if(((read32(p+0x40)|read32(p+0x70)|read32(p+0xa0))&1)||
       (read32(p)&3)||((read32(p+4)|read32(p+0xd0))>>31))return 0;
    return p;
}
static unsigned vop_dclk(unsigned i){return i?1:0x2000;}
static int vop_present(unsigned i){
    return arm_ports[i].present&&!hdmi[i].masked&&arm_ports[i].sink&&
           vop_ready()&&!(read32(rk.cru+0xad0+4*i)&vop_dclk(i))&&
           !(read32(rk.cru+0xad0)&(0x4000u<<i))&&
           (read32(hdmi[i].regs+0x384)&(1u<<(16+8*i)));
}
static int vop_route(unsigned i){
    if(((read32(rk.cru+0x4c0)>>(7+2*i))&3)!=i+1)return 0;
    unsigned route=read32(vop.base+0x28);
    if(((read32(vop.base+0x2c)>>(16+4*i))&7)!=6||
       (route&0xd7)||!(route&(8u<<(2*i)))||((route>>(16+2*i))&3)!=i||
       ((route&(32u>>(2*i)))&&((route>>(18-2*i))&3)==i)||
       (read32(vop.base+0x600)&(1u<<i)))return 0;
    return 1;
}
static int vop_idle(unsigned i,uintptr_t plane){
    if(!plane||(read32(vop.base)&(1u<<i))||
       !(read32(vop.base+0xc00+256*i)&0x80000000))return 0;
    // SYS0, SYS1 and four VPs share one SPI. Leave other owners alone.
    for(unsigned j=0;j<6;j++){
        unsigned en=read32(vop.base+0x80+16*j)&65535;
        if(en&&!(j>=2&&en==VOP_FRAME&&(vop.armed&(1u<<(j-2)))))return 0;
    }
    return 1;
}
#include "rk3588_route.h"
static unsigned vop_active(unsigned total,unsigned sync,unsigned length){
    unsigned start=total-sync;
    return (start<<16)|(start+length);
}
static int vop_timing(unsigned i,const GpuTiming *m,unsigned rate){
    unsigned w=m->width,h=m->height,pitch=(w+15)&~15u;
    if(!rate||w>4096||h>2160||((w|h)&1)||!display_geometry(w,h,pitch,4096ULL*2160*4)||
       m->clock_khz>340000||(rate+500)/1000!=m->clock_khz||m->flags!=3)return 0;
    // Preserve packet contents. If firmware sends an AVI infoframe,
    // accept only the original raster. No FRL, deep colour or YUV here.
    uintptr_t tx=ddc[i].base,t=vop.base+0xc00+256*i;
    unsigned g60=i?0:0x800,g61=i?0x84:1;
    if(!tx||!hdmi_clocks(g60,g61)||!ddc_ready(i)||!rk_clocks(60,g60)||!rk_clocks(61,g61)||
       (read32(tx+0x968)&1)||(read32(0xfd5a800c+12*i)&0xff)||
       (read32(0xfd5a8000)&(3u<<(5+2*i))))return 0;
    if(!(read32(tx+0xaa8)&0x2000))return 1;
    return read32(t+0x48)==((unsigned)m->htotal<<16| (m->hsync_end-m->hsync_start))&&
           read32(t+0x50)==((unsigned)m->vtotal<<16| (m->vsync_end-m->vsync_start))&&
           read32(t+0x4c)==vop_active(m->htotal,m->hsync_start,w)&&
           read32(t+0x54)==vop_active(m->vtotal,m->vsync_start,h);
}
static int vop_tx_idle(uintptr_t tx){
    return !read32(tx+0xaa8)&&!read32(tx+0x960); // No active packets or scrambling.
}
static void vop_offer(unsigned i,const GpuTimings *modes){
    VopStart *s=vop.start+i;
    if(!vop.allocate||vop.irq!=188||arm_ports[i].mode.pixels||s->sink)return;
    if(!modes->count||!arm_ports[i].sink||!rk_powered(RK_VO1))return;
    unsigned rate=hdptx_hz(i);
    if(!rate&&!hdptx_available(i))return;
    if((vop.wake&&!vop_wake(i))||!vop_present(i))return;
    int connect=!vop_route(i);
    uintptr_t p=vop_target(i,connect);
    if(!p)return;
    for(unsigned n=0;n<modes->count;n++){
        const GpuTiming *m=modes->mode+n;
        if(!rate&&!hdptx_rate(m->clock_khz))continue;
        if(!vop_timing(i,m,rate?rate:m->clock_khz*1000))continue;
        if(!rate&&!vop_tx_idle(ddc[i].base))return;
        unsigned w=m->width,h=m->height,pitch=(w+15)&~15u;
        if(s->fb.pixels){
            if(s->fb.width!=w||s->fb.height!=h)continue;
        }else{
            uint32_t *pixels=vop_buffer(pitch,h);
            if(!pixels)continue;
            s->fb=(Display){pixels,w,h,pitch,0};
        }
        s->connect=connect;
        if(connect&&!vop.owned&&!vop.owner)vop.owner=i+1;
        ddc[i].video=1;
        s->cold=!rate;
        s->mode=*m;
        s->plane=p;
        s->sink=arm_ports[i].sink;
        __atomic_fetch_or(&vop.work,1u<<i,__ATOMIC_RELEASE);
        return;
    }
}
static void vop_pixels(VopStart *s){
    uintptr_t p=s->plane;
    unsigned w=s->mode.width,h=s->mode.height;
    // Independent AXI read IDs per eSmart window. RGB uses YRGB only.
    unsigned win=(p-vop.base-0x1800)>>9;
    write32(p+4,(read32(p+4)&~0x1f0u)|((10+2*(win&1))<<4));
    write32(p+8,(read32(p+8)&~2u)|(win&2));
    unsigned dims=((h-1)<<16)|(w-1);
    write32(p+0x20,dims);write32(p+0x24,dims);
    write32(p+0x28,0);write32(p+0x30,0);
    vop_address(p,&s->fb,0);
}
static void vop_program(unsigned i,VopStart *s){
    const GpuTiming *m=&s->mode;
    uintptr_t t=vop.base+0xc00+i*256;
    unsigned w=m->width,h=m->height,hs=m->hsync_end-m->hsync_start;
    unsigned x=vop_active(m->htotal,m->hsync_start,w),y=vop_active(m->vtotal,m->vsync_start,h);
    write32(t+12,2); // four pixels per core clock
    write32(t+0x48,((unsigned)m->htotal<<16)|hs);
    write32(t+0x4c,x);
    write32(t+0x50,((unsigned)m->vtotal<<16)|(m->vsync_end-m->vsync_start));
    write32(t+0x54,y);
    write32(vop.base+0x6e0+i*4,54u<<24);
    write32(t+0x30,((53+w/2)<<16)|hs);
    write32(t+0x34,x);write32(t+0x38,y);
    write32(t+0x3c,0x10001000);write32(t+0x40,0);
    if(s->connect)vop_output(i,s);
    if(s->frame==VOP_PIXELS)vop_pixels(s);
    vop_commit(1u<<i);
    write32(t,15); // full-width VOP bus feeding the RGB8 transmitter
}
static void vop_mask(unsigned i){
    uintptr_t reg=vop.base+0xa0+16*i;
    rk_bits(reg,VOP_FRAME,0);
    rk_bits(reg+4,VOP_FRAME,VOP_FRAME);
    __atomic_fetch_and(&vop.armed,~(1u<<i),__ATOMIC_RELAXED);
}
static int vop_irq(unsigned id){
    if(id!=188||!vop.armed)return 0;
    unsigned done=0;
    for(unsigned i=0;i<2;i++)if((vop.armed&(1u<<i))&&(read32(vop.base+0xa8+i*16)&VOP_FRAME)){
        vop_mask(i);
        done|=1u<<i;
    }
    if(done)__atomic_fetch_or(&vop.work,done,__ATOMIC_RELEASE);
    return done!=0;
}
static void vop_arm(unsigned i,VopStart *s){
    uintptr_t reg=vop.base+0xa0+i*16;
    s->deadline=arm_ticks()+hz/4;
    rk_bits(reg+4,VOP_FRAME,VOP_FRAME);
    __atomic_fetch_or(&vop.armed,1u<<i,__ATOMIC_RELAXED);
    rk_bits(reg,VOP_FRAME,VOP_FRAME);
}
static int vop_start(unsigned i,VopStart *s){
    // Clear in bounded foreground slices before making RAM visible.
    unsigned left=s->fb.pitch*s->fb.height*4-s->cleared;
    if(left){
        unsigned bytes=left>65536?65536:left;
        memset((uint8_t *)s->fb.pixels+s->cleared,0,bytes);
        s->cleared+=bytes;
        if(bytes<left){__atomic_fetch_or(&vop.work,1u<<i,__ATOMIC_RELAXED);return 1;}
    }
    if(!vop_present(i)||vop_target(i,s->connect)!=s->plane)return 0;
    if(s->cold&&s->phy.phase!=PHY_LANES){
        unsigned us=hdptx_step(i,&s->phy,s->mode.clock_khz);
        if(!us)return 0;
        s->deadline=arm_ticks()+((uint64_t)hz*us+999999)/1000000;
        return 1;
    }
    uintptr_t tx=ddc[i].base;
    if(!vop_timing(i,&s->mode,hdptx_hz(i))||(s->cold&&!vop_tx_idle(tx)))return 0;
    if(!vop.armed&&!gic_route(vop.irq,1))return 0;
    if(!vop_clock(i,s->connect)){
        if(!vop.armed)gic_route(vop.irq,0);
        return 0;
    }
    // Ownership transfers to the plane, even if its first IRQ is lost.
    ddc[i].gate60=ddc[i].gate61=0;
    if(s->cold){
        // DVI-compatible RGB8 on TMDS. No audio, scrambling or infoframes.
        write32(tx+0x968,read32(tx+0x968)|16);
        write32(tx+0x44,read32(tx+0x44)&~64u);
    }
    s->frame=VOP_PIXELS;
    vop_arm(i,s);
    vop_program(i,s);
    return 1;
}
// The interrupt only schedules work. Check the active registers before
// progressing from port assignment to layer selection to actual pixels.
static int vop_latched(unsigned i,VopStart *s){
    unsigned bit=1u<<i;
    uintptr_t b=vop.base;
    if(!vop_present(i)||!vop_route(i)||!rk_clocks(52+i,vop_dclk(i))||
       !vop_timing(i,&s->mode,hdptx_hz(i))||(read32(b)&bit)||
       (read32(b+0xc00+i*256)&0x80000000))return 0;
    if(s->frame==VOP_PIXELS){
        if(!(read32(s->plane+0x10)&1)||read32(s->plane+0x14)!=(uintptr_t)s->fb.pixels||
           vop_idle_plane(i)!=s->plane)return 0;
        arm_ports[i].mode=s->fb;
        arm_device[vop.index].driver="VOP2";
        arm_port_revision++;
        arm_display_changed();
        return 1;
    }
    if(read32(b+0x608)!=VOP_PORTS)return 0;
    if(s->frame==VOP_SPLIT){
        write32(b+0x604,VOP_LAYERS);
        s->frame=VOP_LAYER;
    }else{
        if(!vop_split_ready()||vop_idle_plane(i)!=s->plane)return 0;
        vop_pixels(s);
        s->frame=VOP_PIXELS;
    }
    vop_arm(i,s);
    vop_commit(bit);
    return 2; // Next frame armed. An IRQ may already have arrived.
}
static void vop_finish(unsigned i,VopStart *s,int ok){
    if(!s->frame){
        hdptx_stop(i,&s->phy);
        ddc[i].video=0;
        ddc_release(ddc+i);
    }else{
        // Keep clocks and RAM pinned if a plane may still fetch.
        if(!ok&&vop_ready())write32(vop.base+0xc00+i*256,1u<<31);
        if(s->connect){
            unsigned enable=8u<<(2*i);
            if(s->frame==VOP_PIXELS)vop.owned|=enable;
            else if(vop_ready())write32(vop.base+0x28,read32(vop.base+0x28)&~enable);
        }
        if(!vop.armed)gic_route(vop.irq,0);
    }
    s->frame=s->phy.phase=s->deadline=s->sink=0;
    if(vop.owner==i+1){
        vop.owner=0;
        // VP1 is visited next in this turn. VP0 needs another turn.
        if(i&&vop.start[0].sink)__atomic_fetch_or(&vop.work,1,__ATOMIC_RELEASE);
    }
}
static void vop_service(void){
    if(!vop.work&&arm_ticks()<vop.due&&!hdmi_due)return;
    unsigned work=__atomic_exchange_n(&vop.work,0,__ATOMIC_ACQUIRE);
    vop.due=0;
    for(unsigned i=0;i<2;i++){
        VopStart *s=vop.start+i;
        if(!s->sink)continue;
        unsigned bit=1u<<i;
        int same=!hdmi[i].masked&&s->sink==arm_ports[i].sink;
        if(!s->frame){
            if(same&&s->connect&&!vop.owned){
                if(vop.owner&&vop.owner!=i+1)continue;
                vop.owner=i+1;
            }
            if(!same||(arm_ticks()>=s->deadline&&!vop_start(i,s)))vop_finish(i,s,0);
        }else if((work&bit)||!same||arm_ticks()>=s->deadline){
            if(vop.armed&bit)vop_mask(i);
            int result=same&&(work&bit)?vop_latched(i,s):0;
            if(result!=2)vop_finish(i,s,result);
        }
        if(s->deadline&&(!vop.due||s->deadline<vop.due))vop.due=s->deadline;
    }
}
