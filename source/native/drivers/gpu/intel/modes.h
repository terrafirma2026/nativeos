// Skylake desktop DP SST. Keep the firmware PLL, link width, drive table,
// GGTT mapping, stride and display buffer allocation. No port sharing,
// panel sequencing, MST, audio, adaptive voltage adjustment or scaling.
// Intel SKL PRM vol 12, pp 111-114, 167-168, 171-172, 184-185.
// Vol 2c TRANS_* forbids timing changes with the port or transcoder on.
#ifndef NATIVE_INTEL_MODES_H
#define NATIVE_INTEL_MODES_H
#include <stddef.h>
#include "skylake.h"
#include "../timing.h"

typedef struct {
    uint32_t total_h,sync_h,total_v,sync_v,data_m,data_n,link_m,link_n,ddi;
} SklStream;
_Static_assert(sizeof(SklStream)==9*sizeof(uint32_t),"stream comparison requires no padding");
typedef enum {
    SKL_PREPARED,SKL_CAPS,SKL_SETTINGS,SKL_INPUT,SKL_BLANK,SKL_OFF,
    SKL_IDLE,SKL_TRAIN,SKL_CHECK_TRAIN,SKL_NORMAL,SKL_START,SKL_FRAME,
    SKL_VERIFY,SKL_ACTIVE,SKL_RESTORED,SKL_FAULT
} SklPhase;
typedef struct {
    volatile uint8_t *regs;
    SklStream before,after;
    uint32_t port,pipe,d,io,lanes,ls_khz,surface,plane,buf,tp,clock;
    uint32_t frame,delay_us,train_us,frame_us,aux_idle,cdclk;
    uint64_t due,deadline,aux_end;
    unsigned aux_busy,tries,pattern,eq,checks,restore,applying_old;
    uint8_t reply[16],lane[5];
    SklPhase phase;
} SklModeset;

static inline uint32_t skl_mread(const SklModeset *t,unsigned r){
    return skl_de_read(t->regs,r);
}
static inline void skl_mwrite(SklModeset *t,unsigned r,uint32_t v){
    *(volatile uint32_t *)(t->regs+r)=v;
}
static inline uint32_t skl_pll(volatile uint8_t *r,unsigned port){
    uint32_t map=skl_de_read(r,0x6c05c),rates=skl_de_read(r,0x6c058);
    uint32_t status=skl_de_read(r,0x6c060);
    if(port<1||port>3||map==UINT32_MAX||rates==UINT32_MAX||status==UINT32_MAX||
       (map&(1u<<(15+port)))||!(map&(1u<<(port*3))))return 0;
    unsigned pll=(map>>(3*port+1))&3,ctl=(rates>>(6*pll))&63,rate=(ctl>>1)&7;
    if(!(status&(1u<<(8*pll)))||(ctl&33)!=1)return 0;
    return rate==0?540000:rate==1?270000:rate==2?162000:0;
}
// Vol. 2c CDCLK_CTL and vol. 12 Maximum Pipe Pixel Rate. For a single
// unscaled 32-bit plane the ratio is 1. Read the selected frequency and
// cross-check its 10.1 timer encoding. Never change a PLL or CD clock.
static unsigned skl_cd_khz(volatile uint8_t *r){
    uint32_t ctrl=skl_de_read(r,0x46000),pll=skl_de_read(r,0x6c058);
    uint32_t locks=skl_de_read(r,0x6c060);
    unsigned vco=(pll>>1)&7,sel=(ctrl>>26)&3;
    if(vco>5||!(locks&1)||locks==UINT32_MAX||ctrl==UINT32_MAX)return 0;
    static const unsigned freq[2][4]={
        {450000,540000,337500,675000},{432000,540000,308570,617140}
    };
    unsigned khz=freq[vco>=4][sel];
    return (ctrl&2047)==(khz+250)/500-2?khz:0;
}
static inline unsigned skl_stream_clock(const SklStream *s,unsigned link){
    if(!link||!s->link_m||!s->link_n||((s->link_m|s->link_n)&0xff000000))return 0;
    uint64_t khz=((uint64_t)s->link_m*link+s->link_n/2)/s->link_n;
    return khz>=20000&&khz<=600000?(unsigned)khz:0;
}
static inline int skl_timing_ok(const GpuTiming *m){
    return m&&m->width>=64&&m->height&&m->height<=4096&&m->flags<=3&&
        m->width<m->hsync_start&&m->hsync_start<m->hsync_end&&
        m->hsync_end<m->htotal&&m->htotal<=8192&&
        m->height<m->vsync_start&&m->vsync_start<m->vsync_end&&
        m->vsync_end<m->vtotal&&m->vtotal>=m->height+5&&m->vtotal<=8192&&
        m->clock_khz>=20000&&m->clock_khz<=600000&&
        timing_millihz(m)>=20000&&timing_millihz(m)<=240000;
}
static inline SklStream skl_read_stream(volatile uint8_t *r,unsigned d){
    return (SklStream){
        skl_de_read(r,d+0x60000),skl_de_read(r,d+0x60008),
        skl_de_read(r,d+0x6000c),skl_de_read(r,d+0x60014),
        skl_de_read(r,d+0x60030),skl_de_read(r,d+0x60034),
        skl_de_read(r,d+0x60040),skl_de_read(r,d+0x60044),skl_de_read(r,d+0x60400)
    };
}
// Link M/N reports the stream clock. Do not infer it from a monitor's
// preferred timing, which may differ from what GOP actually programmed.
static int skl_mode_current(volatile uint8_t *regs,unsigned pipe,const Display *current,GpuTiming *out){
    if(!out||!skl_plane(regs,pipe,current,skl_live(regs,pipe)))return 0;
    unsigned d=pipe*0x1000;
    SklStream s=skl_read_stream(regs,d);
    unsigned port=(s.ddi>>28)&7;
    if((s.ddi&0x87000000)!=0x82000000||port<1||port>3||
       skl_de_read(regs,0x46140+4*pipe)!=(port+1)<<29||
       skl_de_read(regs,0x60004+d)!=s.total_h||skl_de_read(regs,0x60010+d)!=s.total_v||
       ((s.total_h|s.total_v|s.sync_h|s.sync_v)&0xe000e000))return 0;
    GpuTiming m={
        (s.total_h&8191)+1,(s.total_v&8191)+1,skl_stream_clock(&s,skl_pll(regs,port)),
        (s.total_h>>16)+1,(s.sync_h&8191)+1,(s.sync_h>>16)+1,
        (s.total_v>>16)+1,(s.sync_v&8191)+1,(s.sync_v>>16)+1,(s.ddi>>16)&3
    };
    if(!skl_timing_ok(&m)||m.width!=current->width||m.height!=current->height)return 0;
    *out=m;
    return 1;
}
static inline int skl_link_power(const SklModeset *t){
    unsigned p=skl_mread(t,0x45404),need=0x50000001u|(1u<<(2*t->port+2));
    return p!=UINT32_MAX&&(p&need)==need;
}
static inline int skl_sink_live(const SklModeset *t){
    uint32_t isr=skl_mread(t,0xc4000);
    // Do not send training patterns when another plugged receiver could
    // make the default DDI-to-AUX assignment ambiguous.
    return (isr&(31u<<21))==(1u<<(20+t->port));
}
static inline int skl_boot_ddb(const SklModeset *t){
    uint32_t cfg=skl_mread(t,t->d+0x7027c);
    if((cfg>>16)>895||(cfg>>16)<(cfg&65535)+159||
       skl_mread(t,t->d+0x70240)!=0x800080a0||
       skl_mread(t,t->d+0x70268)>>31)return 0;
    for(unsigned i=1;i<8;i++)if(skl_mread(t,t->d+0x70240+4*i)>>31)return 0;
    return 1;
}
static inline uint32_t skl_pair(unsigned end,unsigned start){
    return ((end-1)<<16)|(start-1);
}
// Pure inspection. The caller has matched the complete target timing
// against this sink's EDID and validated the full destination allocation.
static int skl_mode_prepare(SklModeset *tx,volatile uint8_t *regs,unsigned pipe,
                            const Display *current,const GpuTiming *target){
    GpuTiming old;
    if(!tx||!skl_timing_ok(target)||!skl_mode_current(regs,pipe,current,&old)||
       target->width>current->pitch||target->clock_khz>297000)return 0;
    SklModeset s={.regs=regs,.pipe=pipe,.d=pipe*0x1000,.surface=skl_live(regs,pipe)};
    Display dest=*current;
    dest.width=target->width;dest.height=target->height;
    if(!skl_surface_range(&dest,s.surface)||!skl_flip_capable(regs,pipe,current,s.surface))return 0;
    s.before=skl_read_stream(regs,s.d);
    s.port=(s.before.ddi>>28)&7;
    s.io=0x64000+s.port*0x100;
    s.clock=(s.port+1)<<29;
    s.cdclk=skl_cd_khz(regs);
    s.lanes=1+((s.before.ddi>>1)&7);
    s.ls_khz=skl_pll(regs,s.port);
    if(!s.ls_khz||target->clock_khz>s.cdclk||old.clock_khz>s.cdclk||
       skl_mread(&s,s.d+0x70008)!=0xc0000000||
       !skl_link_power(&s)||!skl_sink_live(&s)||!skl_boot_ddb(&s))return 0;
    s.plane=skl_mread(&s,s.d+0x70180);
    s.buf=skl_mread(&s,s.io);
    s.tp=skl_mread(&s,s.io+0x40);
    uint32_t aux=skl_mread(&s,s.io+0x10);
    if((s.before.ddi&0x87708100)!=0x82000000||
       (s.lanes!=1&&s.lanes!=2&&s.lanes!=4)||((s.buf^s.before.ddi)&14)||
       (s.buf&0x80000080)!=0x80000000||(s.tp&~0x40000u)!=0x80000300||
       (aux&0x80000000)||skl_mread(&s,s.d+0x60410)!=0x21||
       (skl_mread(&s,0x650c0)&(4u<<(pipe*4)))||skl_mread(&s,0x67000)>>31||
       skl_mread(&s,s.io+0x70)>>31||skl_mread(&s,0x6f900)>>31||
       skl_mread(&s,0x6f800)>>31)return 0;
    s.aux_idle=aux&0x2c0003ff;
    // Fixed 8 bpc RGB, 8b/10b link. Keep at least 2% transport margin.
    unsigned capacity=s.ls_khz*s.lanes,demand=3*target->clock_khz;
    if(demand*100>capacity*98||!s.before.data_n||s.before.data_n>0xffffff||
       (s.before.data_m>>24)!=0x7e)return 0;
    uint64_t actual=((uint64_t)(s.before.data_m&0xffffff)*capacity/s.before.data_n)/3;
    if(actual+8<old.clock_khz||actual>old.clock_khz+8)return 0;
    // Keep the 64-symbol TU. Match Intel's fixed Link N and Data N.
    s.after=(SklStream){
        skl_pair(target->htotal,target->width),skl_pair(target->hsync_end,target->hsync_start),
        skl_pair(target->vtotal,target->height),skl_pair(target->vsync_end,target->vsync_start),
        0x7e000000u|(uint32_t)(((uint64_t)demand<<23)/capacity),0x800000,
        (uint32_t)(((uint64_t)target->clock_khz<<19)/s.ls_khz),0x80000,
        (s.before.ddi&~0x30000u)|(target->flags<<16)
    };
    unsigned a=timing_millihz(&old),b=timing_millihz(target);
    s.frame_us=1000000000u/(a<b?a:b)+1;
    *tx=s;
    return 1;
}

static inline int skl_later(SklModeset *t,uint64_t now,unsigned us){
    t->delay_us=us;t->due=now+us;
    return 0;
}
// Native AUX only. One submission or completion per callback, with an
// independent deadline and bounded sink DEFER retries. The AUX mutex
// sequence is unnecessary with PSR/SRD/GTC off (vol 12, p.184).
static int skl_aux(SklModeset *t,uint64_t now,unsigned address,const uint8_t *write,unsigned len){
    unsigned a=t->io+0x10;
    uint32_t c=skl_mread(t,a);
    if(c==UINT32_MAX)return -1;
    if(!t->aux_busy){
        if((c>>31)||!len||len>16)return -1;
        uint32_t header=(write?0x80000000u:0x90000000u)|(address<<8)|(len-1);
        skl_mwrite(t,a+4,header);
        if(write)for(unsigned i=0;i<len;i+=4){
            uint32_t word=0;
            for(unsigned j=0;j<4&&i+j<len;j++)word|=(uint32_t)write[i+j]<<(24-8*j);
            skl_mwrite(t,a+8+i,word);
        }
        // 1600us reply timeout, 18 fast / 32 normal sync pulses.
        skl_mwrite(t,a,0xfe00023fu|((write?4u+len:4u)<<20));
        (void)skl_mread(t,a);
        t->aux_busy=1;t->aux_end=now+4000;
        return skl_later(t,now,100);
    }
    if(c>>31){
        if(now>=t->aux_end)return -1;
        return skl_later(t,now,100);
    }
    t->aux_busy=0;
    unsigned bytes=(c>>20)&31;
    int ok=(c&0x52000000)==0x40000000&&bytes&&bytes<=17;
    uint32_t word=ok?skl_mread(t,a+4):0;
    unsigned reply=word>>28;
    if(ok&&!reply&&bytes==(write?1u:len+1)){
        for(unsigned i=1;i<bytes;i++){
            if(!(i&3))word=skl_mread(t,a+4+i);
            t->reply[i-1]=(uint8_t)(word>>(24-8*(i&3)));
        }
    }else ok=0;
    // Only our own transaction's done/error bits are W1C.
    skl_mwrite(t,a,t->aux_idle|(c&0x52000000));
    if(!ok&&reply==2&&t->tries++<6)return skl_later(t,now,500);
    t->tries=0;
    return ok?1:-1;
}
static int skl_trained(const SklModeset *t,int eq){
    for(unsigned i=0;i<t->lanes;i++){
        unsigned bits=t->reply[i/2]>>((i&1)*4);
        if(!(bits&1)||(eq&&(bits&7)!=7))return 0;
    }
    return !eq||(t->reply[2]&1);
}
static int skl_blank(SklModeset *t,uint64_t now){
    unsigned d=t->d;
    if(skl_mread(t,d+0x70008)!=0xc0000000||skl_live(t->regs,t->pipe)!=t->surface)return -1;
    skl_mwrite(t,d+0x70180,t->plane&0x7fffffff);
    skl_mwrite(t,d+0x7019c,t->surface);
    t->frame=skl_mread(t,d+0x70040);
    t->deadline=now+2*t->frame_us;t->phase=SKL_BLANK;
    return skl_later(t,now,500);
}
static int skl_stop_port(SklModeset *t,uint64_t now){
    // Timings remain immutable until the pipe is off AND the DDI is idle.
    if(skl_mread(t,t->d+0x70008))return -1;
    skl_mwrite(t,t->d+0x60400,t->before.ddi&0x0fffffff);
    skl_mwrite(t,0x46140+t->pipe*4,0);
    skl_mwrite(t,t->io,t->buf&0x7fffffff);
    skl_mwrite(t,t->io+0x40,t->tp&0x7fffffff);
    (void)skl_mread(t,t->io+0x40);
    t->phase=SKL_IDLE;t->deadline=now+2000;
    return skl_later(t,now,10);
}
static int skl_program(SklModeset *t,const SklStream *s){
    unsigned d=t->d;
    if(skl_mread(t,d+0x70008)||(skl_mread(t,d+0x60400)>>28)||
       (skl_mread(t,t->io)&0x80000080)!=0x80||(skl_mread(t,t->io+0x40)>>31))return 0;
    unsigned w=s->total_h&8191,h=s->total_v&4095;
    skl_mwrite(t,d+0x60000,s->total_h);skl_mwrite(t,d+0x60004,s->total_h);
    skl_mwrite(t,d+0x60008,s->sync_h);
    skl_mwrite(t,d+0x6000c,s->total_v);skl_mwrite(t,d+0x60010,s->total_v);
    skl_mwrite(t,d+0x60014,s->sync_v);
    skl_mwrite(t,d+0x6001c,(w<<16)|h);
    skl_mwrite(t,d+0x70190,(h<<16)|w);
    skl_mwrite(t,d+0x60030,s->data_m);skl_mwrite(t,d+0x60034,s->data_n);
    skl_mwrite(t,d+0x60040,s->link_m);skl_mwrite(t,d+0x60044,s->link_n);
    return skl_mread(t,d+0x60000)==s->total_h&&skl_mread(t,d+0x60004)==s->total_h&&
           skl_mread(t,d+0x6000c)==s->total_v&&skl_mread(t,d+0x60010)==s->total_v&&
           skl_mread(t,d+0x60008)==s->sync_h&&skl_mread(t,d+0x60014)==s->sync_v;
}
static int skl_verify_stream(SklModeset *t,const SklStream *s){
    unsigned d=t->d,w=s->total_h&8191,h=s->total_v&4095;
    SklStream live=skl_read_stream(t->regs,d);
    return !__builtin_memcmp(&live,s,sizeof live)&&
        skl_mread(t,d+0x6001c)==((w<<16)|h)&&skl_mread(t,d+0x70190)==((h<<16)|w)&&
        skl_mread(t,d+0x70180)==t->plane&&skl_live(t->regs,t->pipe)==t->surface&&
        skl_mread(t,d+0x70008)==0xc0000000&&skl_mread(t,0x46140+4*t->pipe)==t->clock&&
        skl_mread(t,t->io)==t->buf&&skl_mread(t,t->io+0x40)==t->tp&&
        skl_pll(t->regs,t->port)==t->ls_khz&&skl_cd_khz(t->regs)==t->cdclk;
}

// A failed preflight never changed scanout. A failed switch gets exactly
// one replay of the original stream. Do not rewrite a busy AUX channel,
// live timing registers, or an inaccessible device on any failure path.
static int skl_recover(SklModeset *t,uint64_t now){
    if(t->aux_busy||t->applying_old)return -1;
    t->restore=1;t->tries=0;
    if(t->phase<=SKL_INPUT){t->phase=SKL_RESTORED;return 2;}
    if(t->phase==SKL_BLANK){
        skl_mwrite(t,t->d+0x70180,t->plane);
        skl_mwrite(t,t->d+0x7019c,t->surface);
        return -1; // frame clock stalled, cannot claim a verified restore
    }
    if(t->phase==SKL_OFF||t->phase==SKL_IDLE)return -1;
    if(t->phase>=SKL_START&&(skl_mread(t,t->d+0x70008)>>30))
        return skl_blank(t,now);
    return skl_stop_port(t,now);
}
static int skl_mode_advance(SklModeset *t,uint64_t now){
    unsigned d=t->d;
    const SklStream *s=t->applying_old?&t->before:&t->after;
    int rc;
    if(t->phase==SKL_RESTORED)return 2;
    if(t->phase==SKL_FAULT||!skl_link_power(t))return -1;
    if(t->phase==SKL_ACTIVE){
        if(!t->restore)return 1;
        if(!skl_sink_live(t)||!skl_verify_stream(t,&t->after))return -1;
        return skl_blank(t,now);
    }
    if(t->phase<=SKL_INPUT&&!t->aux_busy&&(t->restore||!skl_sink_live(t)))
        return skl_recover(t,now);
    switch(t->phase){
    case SKL_PREPARED:
        t->phase=SKL_CAPS;
        // fall through
    case SKL_CAPS:
        rc=skl_aux(t,now,0,NULL,15);
        if(!rc)return 0;
        if(rc<0||t->reply[0]<0x11||t->reply[0]>0x14||
           t->reply[1]<t->ls_khz/27000||(t->reply[2]&31)<t->lanes||
           (t->reply[14]&127)>4)return skl_recover(t,now);
        t->eq=t->ls_khz==540000&&(t->reply[2]&0x40)?3:2;
        t->train_us=(t->reply[14]&127)*4000;
        t->phase=SKL_SETTINGS;
        return skl_later(t,now,1);
    case SKL_SETTINGS:
        rc=skl_aux(t,now,0x100,NULL,3+t->lanes);
        if(!rc)return 0;
        if(rc<0||t->reply[0]!=t->ls_khz/27000||
           t->reply[1]!=(t->lanes|((t->tp>>11)&128))||t->reply[2])
            return skl_recover(t,now);
        // Retain only the existing proven lane drive. No guesses about
        // board-specific voltage translation tables or alternative rates.
        for(unsigned i=0;i<t->lanes;i++){
            unsigned v=t->reply[i+3];
            if(v>63||(v&3)+((v>>3)&3)>3)return skl_recover(t,now);
            t->lane[1+i]=(uint8_t)v;
        }
        t->phase=SKL_INPUT;
        return skl_later(t,now,1);
    case SKL_INPUT:
        rc=skl_aux(t,now,0x202,NULL,6);
        if(!rc)return 0;
        if(rc<0||t->restore||!skl_sink_live(t)||!skl_trained(t,1)||
           !skl_verify_stream(t,&t->before))return skl_recover(t,now);
        return skl_blank(t,now);
    case SKL_BLANK:
        if(skl_mread(t,d+0x70040)==t->frame){
            if(now>=t->deadline)return skl_recover(t,now);
            return skl_later(t,now,500);
        }
        if(skl_mread(t,d+0x70008)!=0xc0000000)return skl_recover(t,now);
        skl_mwrite(t,d+0x70008,0);
        t->phase=SKL_OFF;t->deadline=now+2*t->frame_us;
        return skl_later(t,now,500);
    case SKL_OFF:
        if(skl_mread(t,d+0x70008)>>30)
            return now>=t->deadline?-1:skl_later(t,now,500);
        return skl_stop_port(t,now);
    case SKL_IDLE:
        if((skl_mread(t,t->io)&0x80000080)!=0x80)
            return now>=t->deadline?-1:skl_later(t,now,10);
        if(!skl_sink_live(t)||skl_pll(t->regs,t->port)!=t->ls_khz||
           skl_cd_khz(t->regs)!=t->cdclk){
            (void)skl_program(t,&t->before);
            return -1;
        }
        t->applying_old=t->restore;
        if(!skl_program(t,t->restore?&t->before:&t->after)){
            if(t->restore||!skl_program(t,&t->before))return -1;
            t->applying_old=t->restore=1;
        }
        skl_mwrite(t,t->io+0x40,t->tp&~0x700u); // training pattern 1
        skl_mwrite(t,t->io,t->buf);
        (void)skl_mread(t,t->io);
        t->pattern=1;t->phase=SKL_TRAIN;
        return skl_later(t,now,600); // Gen9 buffer enable >518 us
    case SKL_TRAIN:
        if(!t->aux_busy&&(!skl_sink_live(t)||(skl_mread(t,t->io)&0x80000080)!=0x80000000))
            return skl_recover(t,now);
        t->lane[0]=(uint8_t)(0x20|t->pattern); // scrambling disabled
        rc=skl_aux(t,now,0x102,t->lane,t->lanes+1);
        if(!rc)return 0;
        if(rc<0)return skl_recover(t,now);
        t->checks=0;t->phase=SKL_CHECK_TRAIN;
        return skl_later(t,now,t->train_us?t->train_us:t->pattern==1?100:400);
    case SKL_CHECK_TRAIN:
        rc=skl_aux(t,now,0x202,NULL,6);
        if(!rc)return 0;
        if(rc<0||!skl_sink_live(t))return skl_recover(t,now);
        if(!skl_trained(t,t->pattern!=1)){
            if(++t->checks>=5)return skl_recover(t,now);
            return skl_later(t,now,t->train_us?t->train_us:400);
        }
        if(t->pattern==1){
            t->pattern=t->eq;
            skl_mwrite(t,t->io+0x40,(t->tp&~0x700u)|(t->eq==3?0x400:0x100));
            t->phase=SKL_TRAIN;
        }else t->phase=SKL_NORMAL;
        return skl_later(t,now,1);
    case SKL_NORMAL:
        t->lane[0]=0;
        rc=skl_aux(t,now,0x102,t->lane,1);
        if(!rc)return 0;
        if(rc<0||!skl_sink_live(t))return skl_recover(t,now);
        skl_mwrite(t,t->io+0x40,t->tp);
        skl_mwrite(t,0x46140+4*t->pipe,t->clock);
        if(skl_mread(t,t->io+0x40)!=t->tp||skl_mread(t,0x46140+4*t->pipe)!=t->clock)
            return skl_recover(t,now);
        skl_mwrite(t,d+0x60400,s->ddi);
        skl_mwrite(t,d+0x70008,0x80000000);
        t->phase=SKL_START;t->deadline=now+2*t->frame_us;
        return skl_later(t,now,500);
    case SKL_START:
        if(!skl_running(t->regs,t->pipe))
            return now>=t->deadline?skl_recover(t,now):skl_later(t,now,500);
        skl_mwrite(t,d+0x70180,t->plane);
        skl_mwrite(t,d+0x7019c,t->surface);
        t->frame=skl_mread(t,d+0x70040);
        t->phase=SKL_FRAME;t->deadline=now+2*t->frame_us;
        return skl_later(t,now,500);
    case SKL_FRAME:
        if(skl_mread(t,d+0x70040)==t->frame)
            return now>=t->deadline?skl_recover(t,now):skl_later(t,now,500);
        t->phase=SKL_VERIFY;
        // fall through
    case SKL_VERIFY:
        rc=skl_aux(t,now,0x202,NULL,6);
        if(!rc)return 0;
        if(rc<0||!skl_trained(t,1)||!skl_sink_live(t)||!skl_verify_stream(t,s))
            return skl_recover(t,now);
        if(t->applying_old){t->phase=SKL_RESTORED;return 2;}
        if(t->restore)return skl_blank(t,now);
        t->phase=SKL_ACTIVE;
        return 1;
    default:return -1;
    }
}
// One turn only. 0: schedule next turn after delay_us. 1: active,
// 2: original stream retained/restored. -1: unverified, stop programming.
static int skl_mode_step(SklModeset *t,uint64_t now_us,int revert){
    if(!t||!t->regs)return -1;
    if(revert)t->restore=1;
    if(now_us<t->due){t->delay_us=(unsigned)(t->due-now_us);return 0;}
    t->delay_us=0;
    int result=skl_mode_advance(t,now_us);
    if(result<0)t->phase=SKL_FAULT;
    return result;
}
#endif
