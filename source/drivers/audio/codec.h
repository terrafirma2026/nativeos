// HDA immediate commands are exclusive with CORB. Probe only analog paths.
// All waits are bounded, including discovery of a broken codec.
#include "../../core/dma.h"
enum { HD_NODES=128, HD_LINKS=16, HD_HOPS=8, HD_FORMAT=0x11 };
typedef struct { UINT32 caps,pin,config;UINT8 count,link[HD_LINKS]; } HDNode;
typedef struct { UINT8 count,node[HD_HOPS],sel[HD_HOPS]; } HDRoute;
typedef struct {
    HDNode node[HD_NODES];
    HDRoute routes[2][HA_PORTS];
    unsigned ports[2];
    const char *labels[2][HA_PORTS];
    unsigned address,group,id,combo;
    UINT16 old_coef[4];
} HDCodec;
static struct {
    Device *dev;
    volatile UINT8 *regs;
    HDCodec *codec;
    UINT8 *dma;
    EngineChannel channel[2];
    UINT64 deadline,seen,next;
    unsigned irq,fault,stream[2],started,complete,captures,stopping,verbs;
} hd;
#define HA8(off) (*(volatile UINT8 *)(hd.regs+(off)))
#define HA16(off) (*(volatile UINT16 *)(hd.regs+(off)))
#define HA32(off) (*(volatile UINT32 *)(hd.regs+(off)))
static int ha_wait(unsigned off,unsigned mask,unsigned want){
    return io_register(hd.regs+off,1,mask,want,ticks_ms(10),ticks_us(10));
}
static UINT32 ha_cmd(unsigned node,unsigned payload){
    if(hd.fault)return 0;
    if((hd.deadline&&ticks()>hd.deadline)||!ha_wait(0x68,1,0)){hd.fault=1;return 0;}
    HA16(0x68)=2;
    HA32(0x60)=(hd.codec->address<<28)|(node<<20)|payload;
    HA16(0x68)=1;
    if(!ha_wait(0x68,3,2)){hd.fault=1;return 0;}
    UINT32 response=HA32(0x64);HA16(0x68)=2;
    // A fast codec can complete the whole discovery without parking.
    // Issue bounded batches, always releasing the response slot first.
    io_batch(&hd,++hd.verbs);
    return response;
}
static UINT32 ha_param(unsigned n,unsigned p){return ha_cmd(n,0xf0000|p);}
static unsigned ha_type(unsigned n){return hd.codec->node[n].caps>>20&15;}
static void ha_links(unsigned id,HDNode *n){
    unsigned info=ha_param(id,14),width=(info&128)?16:8,per=32/width;
    unsigned top=1u<<(width-1),entry=0;
    for(unsigned i=0;i<(info&127)&&n->count<HD_LINKS;i++){
        if(!(i%per))entry=ha_cmd(id,0xf0200|i);
        unsigned end=entry&(top-1),start=end;
        if((entry&top)&&n->count)start=n->link[n->count-1]+1;
        if(end>=HD_NODES||!start)break;
        for(unsigned j=start;j<=end&&n->count<HD_LINKS;j++)n->link[n->count++]=j;
        entry>>=width;
    }
}
// Walk upstream from a pin to a DAC, or from an ADC to one input pin.
static int ha_path(HDRoute *r,unsigned n,unsigned target,unsigned depth,unsigned *budget){
    if(!*budget||depth==HD_HOPS||!n||n>=HD_NODES)return 0;
    --*budget;
    HDNode *w=hd.codec->node+n;
    if(!w->caps||(w->caps&512))return 0;
    for(unsigned i=0;i<depth;i++)if(r->node[i]==n)return 0;
    r->node[depth]=n;
    unsigned type=ha_type(n);
    if(target?n==target:type==0){r->count=depth+1;return 1;}
    if(depth&&type!=2&&type!=3)return 0;
    for(unsigned i=0;i<w->count;i++)if(ha_path(r,w->link[i],target,depth+1,budget)){
        r->sel[depth]=i;return 1;
    }
    return 0;
}
// The Dell combo jack has no separate mic presence switch. Only
// recognize the ALC255 wiring when the three physical pins match.
static int ha_combo(HDCodec *c){
    return c->id==0x10ec0255&&pci_read(hd.dev->key,0x2c)==0x07a31028&&
        c->node[0x14].config==0x90170150&&c->node[0x1b].config==0x02011020&&
        c->node[0x21].config==0x0221105f&&c->node[0x19].config==0x411111f0&&
        c->node[0x1a].config==0x411111f0;
}
static void ha_ports(unsigned first,unsigned end,unsigned kind,const char *name){
    unsigned in=kind>=8;
    unsigned *count=hd.codec->ports+in;
    for(unsigned n=first;n<end&&*count<HA_PORTS;n++){
        HDNode *w=hd.codec->node+n;
        int jack=hd.codec->combo&&kind==10&&(n==0x19||n==0x1a);
        if(ha_type(n)!=4||!(w->pin&(in?32:16)))continue;
        if(!jack&&((w->config>>30)==1||((w->config>>20)&15)!=kind))continue;
        HDRoute *r=&hd.codec->routes[in][*count];
        unsigned budget=512;
        if(!in)ha_path(r,n,0,0,&budget);
        else for(unsigned j=first;j<end;j++)
            if(ha_type(j)==1&&ha_path(r,j,n,0,&budget))break;
        if(r->count)hd.codec->labels[in][(*count)++]=jack?(n==0x19?"Headset mic":"Mic jack"):name;
    }
}
static int ha_discover(unsigned mask){
    HDCodec *c=hd.codec;
    for(unsigned a=0;a<15;a++)if(mask&(1u<<a)){
        zero((UINT8*)c,sizeof(*c));c->address=a;
        c->id=ha_param(0,0);
        if(!c->id||c->id==~0u)continue;
        unsigned groups=ha_param(0,4),g=groups>>16&127;
        for(unsigned i=0;i<(groups&255)&&g+i<HD_NODES;i++)
            if((ha_param(g+i,5)&255)==1){c->group=g+i;break;}
        if(!c->group)continue;
        ha_cmd(c->group,0x70500);io_delay(ticks_ms(1));
        unsigned list=ha_param(c->group,4),first=list>>16&127,end=first+(list&255);
        if(!first||end>HD_NODES)continue;
        for(unsigned n=first;n<end&&!hd.fault;n++){
            HDNode *w=&c->node[n];w->caps=ha_param(n,9);
            if(w->caps&256)ha_links(n,w);
            if(ha_type(n)==4){
                w->pin=ha_param(n,12);w->config=ha_cmd(n,0xf1c00);
            }
        }
        if(hd.fault)return 0;
        c->combo=ha_combo(c);
        ha_ports(first,end,1,"Speakers");ha_ports(first,end,2,"Headphones");
        ha_ports(first,end,0,"Line out");
        ha_ports(first,end,10,"Microphone");ha_ports(first,end,8,"Line in");
        if(c->ports[0]||c->ports[1])return 1;
    }
    return 0;
}
static void ha_amp(unsigned id,int input,unsigned index,unsigned level,int mute){
    unsigned caps=ha_param((hd.codec->node[id].caps&8)?id:hd.codec->group,input?13:18);
    unsigned gain=caps&127,max=(caps>>8)&127;
    if(gain>max)gain=max;
    gain=gain*level/100;
    ha_cmd(id,0x30000|(input?0x7000:0xb000)|(index<<8)|gain|((mute&&(caps>>31))?128:0));
}
// ALC255 universal jack. Select CTIA headset or microphone-only
// wiring while metering, then restore the codec's previous settings.
static void ha_jack(unsigned pin,int on){
    HDCodec *c=hd.codec;
    if(!c->combo||(pin!=0x19&&pin!=0x1a))return;
    static const UINT8 index[]={0x45,0x1b,0x06,0x03};
    const UINT16 mode[]={pin==0x19?0xd489:0xc489,pin==0x19?0x0c2b:0x0c0b,
                         pin==0x19?0x6104:0x6100,pin==0x19?0x8ea6:0x8aa6};
    for(unsigned i=0;i<4;i++){
        unsigned id=i==3?0x57:0x20;
        ha_cmd(id,0x50000|index[i]);
        if(on){
            c->old_coef[i]=ha_cmd(id,0xc0000);
            ha_cmd(id,0x50000|index[i]);
        }
        ha_cmd(id,0x40000|(on?mode[i]:c->old_coef[i]));
    }
}
static void ha_route(unsigned in,int on){
    SoundChannel *ch=&sound.channels[in];
    if(!ch->count)return;
    HDRoute *r=&hd.codec->routes[in][ch->ports[ch->selected].route];
    unsigned pin=r->node[in?r->count-1:0],converter=r->node[in?0:r->count-1];
    unsigned caps=hd.codec->node[pin].pin;
    if(!on){
        ha_cmd(pin,0x70700);ha_cmd(converter,0x70600);
        if(!in&&(caps&(1u<<16)))ha_cmd(pin,0x70c00);
        if(in)ha_jack(pin,0);
        return;
    }
    for(unsigned i=0;i<r->count;i++){
        unsigned id=r->node[i];HDNode *w=hd.codec->node+id;
        if(w->caps&1024)ha_cmd(id,0x70500);
        if(w->count>1&&ha_type(id)!=2)ha_cmd(id,0x70100|r->sel[i]);
        if(w->caps&4)ha_amp(id,0,0,100,0);
        if(w->caps&2)for(unsigned j=0;j<(w->count?w->count:1);j++)
            ha_amp(id,1,j,in&&id==converter?ch->level:100,j!=r->sel[i]);
    }
    ha_cmd(converter,0x20000|HD_FORMAT);
    ha_cmd(converter,0x70600|((in+1)<<4));
    unsigned control=in?0x20:0x40;
    if(in){
        ha_jack(pin,1);
        if(hd.codec->combo&&pin==0x1a)control|=1;
        else if(caps&(1u<<12))control|=4;
    }
    if(!in&&(caps&8))control|=128;
    ha_cmd(pin,0x70700|control);
    if(!in&&(caps&(1u<<16)))ha_cmd(pin,0x70c02);
}
