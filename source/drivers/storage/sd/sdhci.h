// One outstanding command. The interrupt can report FIFO and transfer
// completion together, so retain all flags until the next command.
static volatile uint32_t sd_events;
static void sdhci_irq(void){
    volatile uint32_t *status=(volatile uint32_t *)(sd+0x30);
    uint32_t flags=*status;
    *status=flags;
    sd_events|=flags;
    io_post(1u<<WAKE_CARD);
}
static int sd_result(void *ctx){
    unsigned flags=sd_events;
    if(flags&0xffff8000u)return IO_FAILED;
    return (flags&*(unsigned *)ctx)?IO_DONE:IO_PENDING;
}
static int sd_wait(unsigned mask){
    int rc=sd_result(&mask);
    if(!rc)rc=park_on(sd_result,&mask,&sd,ticks()+hz/2,INT64_MAX,&io_slots[WAKE_CARD]);
    return rc==IO_DONE;
}
enum { R1=26,R1B=27,R2=9,R3=2,DATA=32 };
static int sd_command(unsigned cmd,unsigned arg,unsigned response,unsigned mode){
    if(sd_get(0x24)&((response&DATA)||response==R1B?3:1))return 0;
    sd_events=0;
    sd_set(8,arg);
    sd_set(12,(cmd<<24)|(response<<16)|mode);
    if(!sd_wait(1))return 0;
    return response!=R1B||sd_wait(2);
}
static int command(unsigned cmd,unsigned arg,unsigned response){
    return sd_command(cmd,arg,response,0);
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
// The Pi's SD host uses a bus alias. Preserve its interrupt-driven FIFO.
// Direct hosts use ADMA2 with a 32-bit descriptor address.
static int sdhci_data(unsigned cmd,uint32_t arg,int wr,unsigned count,uint8_t *p){
    unsigned mode=wr?0:16,bytes=count*512;
    sd_set(4,512|(count<<16));
    if(transfer){
        transfer->desc[1]=(uintptr_t)transfer->data;
        transfer->desc[0]=(bytes<<16)|0x23; // valid, transfer, end
        dma_release();
        sd_set(0x58,(uintptr_t)transfer);
        mode|=1;
        if(count>1)mode|=0x26; // multiple blocks, auto CMD12, block count
    }
    if(!sd_command(cmd,arg,R1|DATA,mode)||(sd_get(16)&0xfdf9a080))goto failed;
    if(!transfer){
        if(!sd_wait(wr?16:32))goto failed;
        for(unsigned i=0;i<512;i+=4){
            uint32_t data;
            if(wr){memcpy(&data,p+i,4);sd_set(32,data);}
            else{data=sd_get(32);memcpy(p+i,&data,4);}
        }
    }
    if(!sd_wait(2))goto failed;
    return 1;
failed:
    sd_set(0x38,0);
    return 0;
}
static int emmc_identify(void){
    uint64_t end=ticks()+hz;
    for(;;){
        if(!command(1,0x40ff8080,R3))return 0;
        if(sd_get(16)&0x80000000)break;
        if(ticks()>=end)return 0;
        io_delay(ticks_ms(10));
    }
    // Sector mode only. CMD3 assigns the RCA on MMC, unlike SD.
    unsigned rca=1u<<16;
    if(!(sd_get(16)&0x40000000)||!command(2,0,R2)||!command(3,rca,R1)||
       !command(7,rca,R1B))return 0;
    uint8_t ext[512];
    if(!card_data(8,0,0,1,ext))return 0;
    // Require the user area, 512-byte logical sectors and no write cache.
    // Never change the boot partition, RPMB selection or cache policy.
    if((ext[179]&7)||ext[61]||ext[33]||ext[192]<2)return 0;
    card_sectors=u32le(ext+212);
    return card_sectors>4194304;
}
static int sd_identify(void){
    if(!command(8,0x1aa,R1)||(sd_get(16)&4095)!=0x1aa)return 0;
    uint64_t end=ticks()+hz;
    do{
        if(!command(55,0,R1)||!command(41,0x40ff8000,R3))return 0;
        if(sd_get(16)&0x80000000)break;
        if(ticks()>=end)return 0;
        io_delay(ticks_ms(10));
    }while(1);
    block_shift=sd_get(16)&0x40000000?0:9;
    card_sectors=1ULL<<(32-block_shift);
    if(!command(2,0,R2)||!command(3,0,R1))return 0;
    uint32_t rca=sd_get(16)&0xffff0000;
    return rca&&command(7,rca,R1B)&&(!block_shift||command(16,512,R1));
}
static int sdhci_start(void){
    int emmc=card.kind==CARD_EMMC;
    if(!card_route())return 0;
    if(!emmc&&!(sd_get(0x24)&(1<<16)))return 0;
    sd_set(0x2c,1<<24);
    io_delay(ticks_ms(5));
    if(sd_get(0x2c)&(1<<24))return 0;
    unsigned caps=sd_get(0x40);
    unsigned mhz=card.prepare?card.prepare(sd):(caps>>8)&255;
    if(transfer){
        if(!mhz||!(caps&(1<<19)))return 0;
    }else if(!mhz)mhz=200;
    sd_set(0x28,0xf00|(transfer?16:0));
    if(!sd_clock((mhz*5+3)/4))return 0;
    sd_set(0x30,~0u);
    unsigned interrupts=transfer?0x03ff0003:0x03ff0033;
    sd_set(0x34,interrupts);
    sd_set(0x38,interrupts);
    if(!command(0,0,0)||!(emmc?emmc_identify():sd_identify()))return 0;
    if(card.kind==CARD_SDHC&&block_shift)return 0;
    if(!sd_clock(mhz<=25?0:(mhz+49)/50))return 0;
    if(transfer)arm_log("SDHCI ADMA2 ready\n");
    return 1;
}
