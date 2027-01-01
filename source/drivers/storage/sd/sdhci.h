// One outstanding command. The interrupt can report FIFO and transfer
// completion together, so retain all flags until the next command.
static uintptr_t sd;
static volatile uint32_t sd_events;
void pi_sd_irq(uintptr_t base){
    volatile uint32_t *status=(volatile uint32_t *)(base+0x30);
    uint32_t flags=*status;
    *status=flags;
    sd_events|=flags;
}
static int sd_result(void *ctx){
    unsigned flags=sd_events;
    if(flags&0xffff8000u)return IO_FAILED;
    return (flags&*(unsigned *)ctx)?IO_DONE:IO_PENDING;
}
static int sd_wait(unsigned mask){
    int rc=sd_result(&mask);
    if(!rc)rc=park_probe(sd_result,&mask,&sd,ticks()+hz/2,hz/2);
    return rc==IO_DONE;
}
static inline uint32_t sd_get(unsigned off){return *(volatile uint32_t *)(sd+off);}
static inline void sd_set(unsigned off,uint32_t v){*(volatile uint32_t *)(sd+off)=v;}
enum { R1=26,R1B=27,R2=9,R3=2,DATA=32 };
static int command(unsigned cmd,unsigned arg,unsigned response){
    if(sd_get(0x24)&1)return 0;
    sd_events=0;
    sd_set(8,arg);
    sd_set(12,(cmd<<24)|(response<<16)|(cmd==17?16:0));
    if(!sd_wait(1))return 0;
    return response!=R1B||sd_wait(2);
}
static int sd_clock(unsigned div){
    unsigned clk=(14u<<16)|((div&255)<<8)|((div&768)>>2)|1;
    sd_set(0x2c,clk);
    io_delay(ticks_ms(2));
    if(!(sd_get(0x2c)&2))return 0;
    sd_set(0x2c,clk|4);
    io_delay(ticks_ms(1));
    return 1;
}
static unsigned block_shift;
static int sd_start(void){
    sd=pi_sd_port();
    if(!sd||!(sd_get(0x24)&(1<<16)))return 0;
    sd_set(0x2c,1<<24);
    io_delay(ticks_ms(5));
    if(sd_get(0x2c)&(1<<24))return 0;
    sd_set(0x28,0xf00);
    unsigned mhz=(sd_get(0x40)>>8)&255;
    if(!mhz)mhz=200;
    if(!sd_clock((mhz*5+3)/4))return 0;
    sd_set(0x30,~0u);
    sd_set(0x34,0x03ff0033);
    sd_set(0x38,0x03ff0033);
    if(!command(0,0,0)||!command(8,0x1aa,R1)||(sd_get(16)&4095)!=0x1aa)return 0;
    uint64_t end=ticks()+hz;
    do{
        if(!command(55,0,R1)||!command(41,0x40ff8000,R3))return 0;
        if(sd_get(16)&0x80000000)break;
        if(ticks()>=end)return 0;
        io_delay(ticks_ms(10));
    }while(1);
    block_shift=sd_get(16)&0x40000000?0:9;
    if(!command(2,0,R2)||!command(3,0,R1))return 0;
    uint32_t rca=sd_get(16)&0xffff0000;
    return rca&&command(7,rca,R1B)&&(!block_shift||command(16,512,R1))&&sd_clock((mhz+49)/50);
}
static int sector(int wr,uint32_t lba,uint8_t *buf){
    if(sd_get(0x24)&3)return 0;
    sd_set(4,512|(1u<<16));
    if(!command(wr?24:17,lba<<block_shift,R1|DATA)||!sd_wait(wr?16:32))return 0;
    for(int i=0;i<512;i+=4){
        uint32_t data;
        if(wr){memcpy(&data,buf+i,4);sd_set(32,data);}
        else{data=sd_get(32);memcpy(buf+i,&data,4);}
    }
    return sd_wait(2);
}
static int pi_blocks(int wr,uint32_t first,unsigned count,uint8_t *p){
    for(unsigned i=0;i<count;i++)if(!sector(wr,first+i,p+512*i))return 0;
    return 1;
}
