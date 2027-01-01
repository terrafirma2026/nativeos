// DesignWare unrolled outbound regions. Region 1 is shared between
// CFG0 and port I/O. Preserve both halves of every address across use.
#include "direct.h"
typedef struct {uint32_t word[7],upper;} DwWindow;
static DwWindow dw_save(uintptr_t reg){
    DwWindow w;
    for(unsigned i=0;i<7;i++)w.word[i]=read32(reg+4*i);
    w.upper=read32(reg+32);
    return w;
}
static int dw_set(uintptr_t reg,DwWindow w){
    write32(reg+4,0);
    if(read32(reg+4)>>31)return 0;
    for(unsigned i=2;i<7;i++)write32(reg+4*i,w.word[i]);
    write32(reg+32,w.upper);
    write32(reg,w.word[0]);
    write32(reg+4,w.word[1]);
    for(unsigned i=0;i<7;i++)if(read32(reg+4*i)!=w.word[i])return 0;
    return read32(reg+32)==w.upper;
}
static int dw_memory(DwWindow w,uint32_t bridge,PciRange *range){
    const uint32_t *v=w.word;
    if(v[0]||v[1]!=0x80000000u||v[3]||v[6]||v[2]!=v[5]||w.upper)return 0;
    uint32_t lo=(bridge&0xfff0)<<16,hi=bridge|0xfffff;
    if(range->first<lo)range->first=lo;
    if(range->first<v[2])range->first=v[2];
    if(range->last>hi)range->last=hi;
    if(range->last>v[4])range->last=v[4];
    return range->first<=range->last;
}
typedef struct {uintptr_t dbi,cfg;uint32_t buses;PciRange range;} DwPort;
static uint32_t dw_endpoint(DwPort port,const PciMatch *match,int claim,uint32_t *id){
    uintptr_t dbi=port.dbi,cfg=port.cfg,mem=dbi+0x300000,atu=mem+0x200;
    uint32_t cmd=read32(dbi+4),bus=read32(dbi+24),bridge=read32(dbi+32);
    unsigned primary=bus&255,secondary=(bus>>8)&255;
    DwWindow io=dw_save(atu),memory=dw_save(mem);
    int cold=!(cmd&7);
    if(((read32(dbi+12)>>16)&127)!=1||(read32(dbi+0x3c)&(1u<<22))||
       ((io.word[1]>>31)&&(io.word[0]&31)!=2))return 0;
    if(cold){
        if(!claim||(bus&0xffffff)||(memory.word[1]>>31)||(io.word[1]>>31))return 0;
        secondary=(port.buses>>8)&255;
    }else if((cmd&6)!=6||(primary&&primary!=(port.buses&255))||
             secondary!=primary+1||secondary>((bus>>16)&255)||
             !dw_memory(memory,bridge,&port.range))return 0;
    uint32_t addr=0;
    if(cold){
        uint32_t buses=(bus&0xff000000)|port.buses;
        write32(dbi+24,buses);
        if(read32(dbi+24)!=buses)goto restore;
    }
    DwWindow access={{4,0x80000000,cfg,0,cfg+0xfffff,secondary<<24,0},0};
    if(!dw_set(atu,access))goto restore;
    if(!pci_identify(cfg,match,id))goto restore;
    if(!claim){
        addr=cfg; // inventory only, never handed to the storage driver
        goto restore;
    }
    uint32_t ep=read32(cfg+4);
    if(!pci_inta(cfg,ep))goto restore;
    if(cold){
        if(ep&7)goto restore;
        uint32_t start=port.range.first,end=port.range.last;
        uint32_t window=(start>>16)|(end&0xfff00000);
        DwWindow map={{0,0x80000000,start,0,end,start,0},0};
        write32(dbi+32,window);
        if(read32(dbi+32)!=window||!dw_set(mem,map)||!pci_command(dbi,cmd|6))goto restore;
    }
    addr=pci_claim(cfg,ep,match,port.range);
restore:
    if(!dw_set(atu,io)&&!dw_set(atu,io))addr=0;
    if(cold&&!addr){
        pci_command(dbi,cmd);
        dw_set(mem,memory);
        write32(dbi+32,bridge);
        write32(dbi+24,bus);
    }
    return addr;
}
