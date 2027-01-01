// MP spec 1.4 tables 4-8..4-10 and appendix D. Direct PCI assignments
// only. Neither a PCI Interrupt Line byte nor an ISA override proves a route.
static const UINT8 *mp_table;
static UINT32 pin_read(volatile UINT32 *io,unsigned reg){
    io[0]=reg;
    return io[4];
}
static int pin_write(volatile UINT32 *io,unsigned reg,UINT32 value){
    io[0]=reg;
    io[4]=value;
    return io[4]==value;
}
static int pci_pin_entry(const UINT8 *p){
    unsigned flags=u16le(p+2);
    return !p[1]&&p[6]!=255&&p[5]<128&&
           (flags==0||flags==3||flags==12||flags==15);
}
static UINT32 pin_target(const UINT8 *table,UINT32 key,unsigned pin,unsigned *input){
    if(!table||!pin||pin>4)return 0;
    unsigned bus=(key>>16)&255,source=((key>>9)&124)|(pin-1);
    unsigned bytes=u16le(table+4),entries=u16le(table+34),pci=0;
    const UINT8 *end=table+bytes,*route=NULL;
    if(bytes<44)return 0;
    for(const UINT8 *p=table+44;p<end;){
        unsigned len=*p?8:20;
        if(*p>4||end-p<len||!entries--)return 0;
        if(*p==1&&p[1]==bus){
            if(pci||!eq(p+2,(const UINT8 *)"PCI   ",6))return 0;
            pci=1;
        }
        if(*p==3&&p[4]==bus&&p[5]==source){
            if(route||!pci_pin_entry(p))return 0;
            route=p;
        }
        p+=len;
    }
    if(entries||!pci||!route)return 0;
    UINT32 addr=0;
    for(const UINT8 *p=table+44;p<end;p+=*p?8:20){
        if(*p==2&&p[1]==route[6]){
            if(addr||!(p[3]&1))return 0;
            addr=u32le(p+4);
        }
        if(*p!=3||p==route||p[7]!=route[7]||(p[6]!=255&&p[6]!=route[6]))continue;
        if(!pci_pin_entry(p))return 0;
        if(p[4]!=bus){
            unsigned matches=0;
            for(const UINT8 *b=table+44;b<end;b+=*b?8:20)
                if(*b==1&&b[1]==p[4]&&eq(b+2,(const UINT8 *)"PCI   ",6))matches++;
            if(matches!=1)return 0;
        }
    }
    *input=route[7];
    return addr;
}
