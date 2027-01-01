// A single function on a dedicated PCI link. No allocator, mapping or
// polling is needed after attach. A running function keeps its BARs.
#pragma once
typedef struct {
    uint32_t cls,id,bar,bytes;
    int (*idle)(uintptr_t);
} PciMatch;
typedef struct {uint32_t first,last;} PciRange;
typedef struct {uint32_t old,size,addr;} PciBar;

static int pci_command(uintptr_t cfg,uint32_t cmd){
    write32(cfg+4,cmd&65535); // never echo write-one-to-clear status
    return !((read32(cfg+4)^cmd)&65535);
}
static int pci_identify(uintptr_t cfg,const PciMatch *m,uint32_t *id){
    *id=read32(cfg);
    return (*id&65535)&&(*id&65535)!=65535&&(!m->id||*id==m->id)&&
           read32(cfg+8)>>8==m->cls&&!((read32(cfg+12)>>16)&255);
}
static int pci_inta(uintptr_t cfg,uint32_t cmd){
    if((cmd&1024)||((read32(cfg+0x3c)>>8)&255)!=1)return 0;
    unsigned ptr=cmd&(1<<20)?read32(cfg+0x34)&255:0;
    for(unsigned i=0;ptr;i++){
        if(i>=48||ptr<64||(ptr&3))return 0;
        uint32_t cap=read32(cfg+ptr);
        if(((cap&255)==5&&(cap&(1u<<16)))||((cap&255)==17&&(cap>>31)))return 0;
        ptr=cap>>8&255;
    }
    return 1;
}
// Probe only with all decoders and bus mastering off. Restore each pair
// before interpreting it. Every memory BAR must fit the 32-bit aperture.
static int pci_size_bars(uintptr_t cfg,PciBar *bars){
    for(unsigned i=0;i<6;i++){
        uintptr_t reg=cfg+16+4*i;
        uint32_t old=read32(reg);
        if(old&1)continue;
        int wide=old&4;
        if((old&2)||(wide&&(i==5||read32(reg+4))))return 0;
        write32(reg,~0u);
        if(wide)write32(reg+4,~0u);
        uint32_t mask=read32(reg),high=wide?read32(reg+4):~0u;
        if(wide)write32(reg+4,0);
        write32(reg,old);
        if(read32(reg)!=old||(wide&&read32(reg+4))){
            if(wide)write32(reg+4,0);
            write32(reg,old);
            return 0;
        }
        if(high!=~0u||((mask^old)&15))return 0;
        if(!mask&&!old)continue;
        uint32_t size=0u-(mask&~15u);
        if(!size||(size&(size-1)))return 0;
        bars[i]=(PciBar){old,size,old&~15u};
        if(wide)i++;
    }
    return 1;
}
static int pci_place_bars(PciBar *bars,PciRange range){
    // Reserve firmware assignments first. Place the largest remaining
    // window in the first aligned hole. There are at most six BARs.
    for(unsigned i=0;i<6;i++){
        PciBar a=bars[i];
        if(!a.addr)continue;
        if((a.addr&(a.size-1))||a.addr<range.first||a.addr+a.size-1>range.last)return 0;
        for(unsigned j=0;j<i;j++){
            PciBar b=bars[j];
            if(b.addr&&a.addr<=b.addr+b.size-1&&b.addr<=a.addr+a.size-1)return 0;
        }
    }
    for(unsigned slot=0;slot<6;slot++){
        PciBar *next=NULL;
        for(unsigned i=0;i<6;i++)
            if(!bars[i].addr&&bars[i].size&&(!next||bars[i].size>next->size))next=bars+i;
        if(!next)return 1;
        uint64_t pos=range.first,mask=next->size-1;
        for(;;){
            pos=(pos+mask)&~mask;
            if(pos+mask>range.last)return 0;
            unsigned j=0;
            for(;j<6;j++){
                PciBar b=bars[j];
                if(b.addr&&pos<=b.addr+b.size-1&&b.addr<=pos+mask){
                    pos=(uint64_t)b.addr+b.size;
                    break;
                }
            }
            if(j==6)break;
        }
        next->addr=pos;
    }
    return 1;
}
static uint32_t pci_claim(uintptr_t cfg,uint32_t cmd,const PciMatch *m,PciRange range){
    if(!range.first||range.first>range.last||m->bar>=6||!m->bytes)return 0;
    PciBar bars[6]={0};
    uint32_t addr;
    if(cmd&2){
        uintptr_t reg=cfg+16+4*m->bar;
        uint32_t bar=read32(reg);
        addr=bar&~15u;
        if((bar&3)||((bar&4)&&(m->bar==5||read32(reg+4)))||(addr&4095)||
           addr<range.first||(uint64_t)addr+m->bytes-1>range.last)return 0;
        if(cmd&4)return addr;
    }else{
        if((cmd&5)||(read32(cfg+0x30)&1)||!pci_size_bars(cfg,bars)||
           bars[m->bar].size<m->bytes||!pci_place_bars(bars,range))return 0;
        addr=bars[m->bar].addr;
        for(unsigned i=0;i<6;i++){
            if(!bars[i].size||(bars[i].old&~15u))continue;
            uintptr_t reg=cfg+16+4*i;
            write32(reg,bars[i].addr);
            if(read32(reg)!=(bars[i].addr|bars[i].old))goto undo;
        }
        if(!pci_command(cfg,cmd|2))goto undo;
    }
    if(m->idle(addr)&&pci_command(cfg,cmd|6))return addr;
undo:
    if(pci_command(cfg,cmd))
        for(unsigned i=0;i<6;i++)
            if(bars[i].size&&!(bars[i].old&~15u))write32(cfg+16+4*i,bars[i].old);
    return 0;
}
