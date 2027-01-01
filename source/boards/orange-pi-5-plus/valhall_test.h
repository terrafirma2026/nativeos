// Decode the v10 compute subset from the programmed AS1 mappings. The
// model reads the actual shader, descriptors and grid, with no access to
// the driver's private queue or its reference pixel function.
static uint64_t *va_code(uint64_t *pt,uint64_t va){
    assert(!(va&4095));
    for(int shift=39;shift>12;shift-=9){
        uint64_t next=pt[(va>>shift)&511];
        assert((next&4095)==3);
        pt=(void *)(uintptr_t)(next-3);
    }
    uint64_t page=pt[(va>>12)&511];
    assert((page&0xffffffff00000fffull)==0xec3);
    return (void *)(uintptr_t)(page&0xfffff000);
}
static void va_thread(uint64_t *gpu,const uint64_t *code,unsigned x,unsigned y,const uint32_t *u){
    uint32_t r[64]={[60]=x,[61]=y};
    unsigned loaded=0,stored=0,busy=0;
    for(unsigned i=0;i<32;i++){
        uint64_t ins=code[i];
        unsigned op=(ins>>48)&511,d=(ins>>40)&63,a=ins&255,b=(ins>>8)&255;
        switch(op){
        case 0x110:
            assert(a==192||a<64);
            r[d]=(a==192?0:r[a])+(uint32_t)(ins>>8);break;
        case 0xa0:
            assert(a<64&&(b<64||(u&&b>=128&&b<136)));
            if(((ins>>16)&15)==10)r[d]=r[a]*(b<64?r[b]:u[b-128]);
            else{assert(!(ins>>16&15));r[d]=r[a]+(b<64?r[b]:u[b-128]);}
            break;
        case 0xb4:
            assert(a<64&&b==202&&((ins>>22)&0x3ffff)==64);
            r[d]=(r[a]>>8)&r[(ins>>16)&63];
            break;
        case 0x91:assert(u&&a==130);r[d]=u[2];break;
        case 0x1a3:
            assert(a<63&&!r[a+1]&&b<64&&((ins>>16)&15)==7);
            r[d]=r[a]+(r[b]<<((ins>>20)&7));break;
        case 0x60:case 0x61:{
            int store=op==0x61;
            int byte=!store&&((ins>>8)&0xffffffff)==0x82000000u;
            assert(a<63&&!r[a+1]&&(byte||!(r[a]&3))&&!busy);
            assert(byte||((ins>>8)&0xffffffff)==(store?0x02180000u:0x82180000u));
            void *word=(void *)(uintptr_t)mc_mapping(gpu,48,r[a],!store);
            assert(word);
            if(store){assert((u||loaded)&&!stored);stored=1;*(uint32_t *)word=r[d];}
            else{assert(!loaded);loaded=1;r[d]=byte?*(uint8_t *)word:*(uint32_t *)word;}
            busy=1;break;
        }
        case 0:break;
        default:assert(0);
        }
        unsigned flow=ins>>59;
        if(flow==1)busy=0;
        else if(flow==15){assert(stored&&(u||loaded)&&!busy);return;}
        else assert(!flow);
    }
    assert(0);
}
static unsigned va_dispatch(uint64_t *gpu,const uint64_t *ring,unsigned words){
    unsigned reg[40]={0},resources=0,compute=0,flushed=0,pending=0,slots=0;
    for(unsigned i=0;i<words;i++){
        uint64_t cmd=ring[i];
        unsigned d=(cmd>>48)&255;
        switch(cmd>>56){
        case 34:resources=cmd&15;break;
        case 23:slots=cmd&255;break;
        case 1:assert(d<39&&!(d&1));reg[d]=cmd;reg[d+1]=(cmd>>32)&65535;break;
        case 2:assert(d<40);reg[d]=cmd;break;
        case 4:{
            assert(resources==1&&slots==1&&!pending&&!(cmd>>16&0xffffffffffull));
            assert(!reg[0]&&!reg[1]&&!reg[17]&&!reg[25]);
            assert(!(reg[16]&31)&&!(reg[24]&63)&&!reg[32]&&!reg[34]&&!reg[35]&&!reg[36]);
            uint64_t *spd=(void *)(uintptr_t)mc_mapping(gpu,48,reg[16],1);
            uint64_t *tsd=(void *)(uintptr_t)mc_mapping(gpu,48,reg[24],1);
            assert(spd&&spd[0]==0x300000000018ull&&!(spd[1]>>32)&&tsd&&tsd[0]==(31ull<<32));
            uint64_t *code=va_code(gpu,spd[1]&~4095ull)+((spd[1]&4095)/8);
            const uint32_t *u=NULL;
            if(reg[9]){
                assert(reg[9]==4u<<24&&!(reg[8]&31)&&reg[33]==0x80000000);
                u=(void *)(uintptr_t)mc_mapping(gpu,48,reg[8],1);assert(u);
            }else assert(!reg[8]);
            unsigned w=((reg[33]&1023)+1)*reg[37],h=(((reg[33]>>10)&1023)+1)*reg[38];
            assert(reg[39]==1&&(u?(w&&h&&w<=800&&h<=480):(w==32&&h==16&&!(reg[33]>>20))));
            for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)va_thread(gpu,code,x,y,u);
            compute=1;pending=2;break;
        }
        case 3:
            pending&=~(cmd>>16);
            if(flushed&&!pending)return i+1;
            break;
        case 36:
            assert(compute&&!pending&&!resources&&d==0&&(cmd&4095)==0x233);
            assert(((cmd>>40)&255)==32&&!reg[32]);pending=1;flushed=1;break;
        default:assert(0);
        }
    }
    assert(0);return 0;
}
