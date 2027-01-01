// 8265 DQA command queue 0, FIFO 7. One command in flight.
// Commands and lengths are selected by the local driver only.
static int iwl_scheduler(unsigned reported){
    unsigned base=iwl_peripheral(0xa02c00);
    wifi.scd=base;
    if(!base||base!=reported||(base&3)||base>0xfff000)return 0;
    // Clear scheduler context, transmit status and translation table.
    IW(0x410)=base+0x600;
    for(unsigned i=0x600;i<0x81c;i+=4)IW(0x418)=0;
    iwl_write_peripheral(0xa02c08,(UINTN)(wifi.dma+IWL_BC*4096)>>10);
    iwl_write_peripheral(0xa02e54,0);
    iwl_write_peripheral(0xa02d0c,1u<<19);
    iwl_write_peripheral(0xa02e48,iwl_peripheral(0xa02e48)&~1u);
    IW(0x460)=0;
    iwl_write_peripheral(0xa02c68,0);
    IW(0x410)=base+0x604;
    IW(0x418)=0x00400040; // window and frame limit = 64
    iwl_write_peripheral(0xa02d0c,0x017f001f);
    iwl_write_peripheral(0xa02e54,1);
    iwl_write_peripheral(0xa02c10,0xff);
    for(unsigned i=0;i<8;i++)IW(0x1d00+32*i)=0x80000008;
    IW(0x1e98)|=2;
    return 1;
}
// Return pages in groups of eight. Keep a guard group so a returned
// packet remains valid until the next receive call.
static int iwl_recycle(void){
    UINT32 ticket=channel_ticket(&iwl_rx);
    if(!channel_retire(&iwl_rx,ticket))return 0;
    wifi.events++;wifi.offset=0;
    if(!(wifi.events&7)){
        if(!channel_post_n(&iwl_rx,ticket,8))return 0;
        dma_publish32(&IW(0x1bc8),(wifi.events-8)&255);
    }
    return 1;
}
// The ALIVE and runtime consumers share the same posted range and
// sample the hardware producer once per turn, including across wrap.
static int iwl_rx_head(unsigned *count){
    if(!channel_live(&iwl_rx))return 0;
    volatile UINT16 *closed=(void *)(wifi.dma+1024);
    unsigned bits=IW(8);wifi.csr|=bits;
    if(bits&0x22000000){
        wifi.status=bits==~0u?"Controller inaccessible":"Firmware error";
        iwl_cancel();return 0;
    }
    if(bits){
        IW(8)=bits;
        if(bits&0x80000008)IW(16)=0x40030000;
        if(bits&0x08000000)IW(16)=3;
    }
    *count=*closed&255;
    fence();
    if(((*count-wifi.events)&255)>channel_pending(&iwl_rx)){
        wifi.status="Invalid RX index";iwl_cancel();return 0;
    }
    return 1;
}
static void sta_tx_done(const UINT8 *p);
static int iwl_receive(void *ctx){
    unsigned count;
    if(!iwl_rx_head(&count))return IO_FAILED;
    while((wifi.events&255)!=count){
        unsigned off=wifi.offset;
        const UINT8 *p=wifi.dma+IWL_RX*4096+4096*(wifi.events&255)+off;
        unsigned word=iwl_le(p);
        if(!word||word==0x55550000){if(!iwl_recycle())return IO_FAILED;continue;}
        unsigned len=word&0x3fff;
        if(len<4||len>4092-off){iwl_cancel();return IO_FAILED;}
        wifi.offset+=((len+4+63)&~63u);
        if(wifi.offset==4096&&!iwl_recycle())return IO_FAILED;
        wifi.last=u16le(p+4);wifi.seq=u16le(p+6);wifi.pkt_len=len;
        // Command waits and scan service drain the same notification ring.
        // Retire station TX here so a concurrent command cannot eat its ACK.
        if(wifi.last==0x1c)sta_tx_done(p);
        *(const UINT8 **)ctx=p;return IO_DONE;
    }
    return IO_PENDING;
}
static const UINT8 *iwl_next(UINT64 until){
    const UINT8 *packet=NULL;
    if(!until)iwl_receive(&packet);
    // An unrelated notification must not extend a command indefinitely.
    else if(!tick_before(until,ticks())){
        static unsigned received;
        io_irq_probe(iwl_receive,&packet,&wifi,&wifi_irqs,WAKE_WIFI,until);
        // Command replies can arrive behind a continuous run of notifications.
        if(packet&&!(++received&31)&&io_checkpoint)io_checkpoint(&wifi);
    }
    return packet;
}
static UINT32 iwl_command_begin(UINT64 timeout){
    if(!channel_live(&iwl_rx))return 0;
    return channel_begin(&iwl_request,channel_deadline(ticks(),timeout));
}
static const UINT8 *iwl_reply(UINT32 ticket,unsigned code){
    const UINT8 *p;
    while(channel_active(&iwl_request,ticket)&&(p=iwl_next(iwl_request.end))){
        if(p[4]!=(code&255)||wifi.seq!=wifi.commands-1)continue;
        if(!channel_retire(&iwl_request,ticket)||(p[5]&0x40))return NULL;
        return p;
    }
    channel_cancel(&iwl_request,ticket);
    return NULL;
}
// All DQA queues use the same TFD. TB0 holds up to 20 command bytes,
// TB1 the remaining header and TB2 a station frame body, if present.
static void iwl_tfd(unsigned queue,unsigned index,UINT8 *cmd,unsigned header,unsigned body){
    UINT8 *tfd=wifi.dma+4096*(IWL_TX+queue*IWL_TFD_PAGES)+128*index;
    zero(tfd,128);
    unsigned first=header<20?header:20;
    unsigned lengths[]={first,header-first,body};
    for(unsigned i=0;i<3&&lengths[i];i++){
        UINT32 addr=(UINTN)cmd;
        cp(tfd+4+6*i,(const UINT8 *)&addr,4);
        *(UINT16 *)(tfd+8+6*i)=lengths[i]<<4;
        cmd+=lengths[i];tfd[3]++;
    }
}
static UINT32 iwl_submit(unsigned code,const void *data,unsigned bytes,int runtime){
    unsigned idx=wifi.commands,h=runtime&&code>255?8:4;
    if(runtime){
        if(idx>=255||bytes>4096-h||!iwl_radio_on())return 0;
    }else if(idx>=5||bytes>12)return 0;
    UINT32 ticket=iwl_command_begin(!runtime&&code==0x6a?hz*2:ticks_ms(250));
    if(!ticket)return 0;
    if(runtime)wifi.response=NULL;
    UINT8 *cmd=wifi.dma+(runtime?(1+idx%32)*4096:2048+64*idx);
    zero(cmd,runtime?h:64);
    cmd[0]=code;cmd[1]=code>>8;cmd[2]=idx;
    if(h==8){cmd[4]=bytes;cmd[5]=bytes>>8;}
    cp(cmd+h,data,bytes);
    iwl_tfd(0,idx,cmd,h+bytes,0);
    dma_publish32(&IW(0x460),++wifi.commands);
    return ticket;
}
static UINT32 iwl_post(unsigned code,const void *data,unsigned bytes){
    return iwl_submit(code,data,bytes,0);
}
static const UINT8 *iwl_nvm(unsigned section,unsigned size){
    if(wifi.commands>=3||size>256||!size)return NULL;
    // Read offset zero from the NVM cache. The final chunk can be short.
    UINT8 request[8]={0,0,section,0,0,0,0,8};
    UINT32 ticket=iwl_post(0x88,request,sizeof request);
    const UINT8 *p=iwl_reply(ticket,0x88);
    if(!p||wifi.pkt_len<12)return NULL;
    // API 36 returned 0x5a01 for SW section 1. The low byte holds
    // the section ID on this part.
    wifi.nvm_status=u16le(p+14);wifi.section=p[12];wifi.bytes=u16le(p+10);
    if(wifi.nvm_status||u16le(p+8)||wifi.bytes<size||wifi.bytes>2048||
       wifi.pkt_len<12+wifi.bytes||wifi.section!=section)return NULL;
    wifi.replies++;
    return p+16;
}
static void iwl_inventory(unsigned reported){
    if(!iwl_scheduler(reported)){wifi.status="INIT / scheduler mismatch";return;}
    const UINT8 *sw=iwl_nvm(1,4);
    if(!sw){wifi.status="INIT / NVM unavailable";return;}
    wifi.nvm=iwl_le(sw);
    const UINT8 *phy=iwl_nvm(12,8);
    if(!phy){wifi.status="INIT / no antenna data";return;}
    wifi.txant=phy[3]&15;wifi.rxant=phy[3]>>4;
    const UINT8 *reg=iwl_nvm(3,51*2);
    if(!reg){wifi.status="INIT / no channel data";return;}
    for(unsigned i=0;i<51;i++)if(u16le(reg+2*i)&1){
        wifi.channels[i>=14]++;wifi.permitted|=1ULL<<i;
    }
    wifi.status="Radio initialized / offline";
}

// Collect only calibration records for the current boot. The allocator
// retains all receive pages until the card has acknowledged DMA shutdown.
static int iwl_phy_record(const UINT8 *p,unsigned n){
    if(n<4||wifi.cal_count>=64)return 0;
    unsigned kind=u16le(p),size=u16le(p+2);
    if(!size||size>n-4||!(kind==1||kind==2||kind==4||kind==5))return 0;
    if(kind>=4&&size<2)return 0;
    if(!wifi.cal||size>4084||size+4>65536-wifi.cal_used)return 0;
    wifi.record[wifi.cal_count]=wifi.cal_used;
    cp(wifi.cal+wifi.cal_used,p,size+4);wifi.cal_used+=size+4;
    wifi.cal_types|=1u<<kind;wifi.cal_count++;wifi.cal_bytes+=size;
    return 1;
}
static void iwl_calibrate(const IwlBundle *fw){
    UINT32 tx=wifi.txant&(fw->phy>>16)&15,rx=wifi.rxant&(fw->phy>>20)&15;
    if(!tx||!rx||!fw->calib[1]||!iwl_radio_on())return;
    wifi.status="Antenna setup failed";
    UINT32 ticket=iwl_post(0x98,&tx,4);
    if(!iwl_reply(ticket,0x98)||!iwl_radio_on())return;
    const UINT8 *p;
    UINT32 params[3]={(fw->phy&~0xff0000u)|(tx<<16)|(rx<<20),
                      iwl_le(fw->calib[1]),iwl_le(fw->calib[1]+4)};
    wifi.status="Calibration incomplete";
    ticket=iwl_post(0x6a,params,sizeof params);
    while(channel_active(&iwl_request,ticket)&&(p=iwl_next(iwl_request.end))){
        if(!iwl_radio_on())break;
        if(wifi.last==0x6b&&!iwl_phy_record(p+8,wifi.pkt_len-4)){
            wifi.status="Invalid calibration data";break;
        }
        if(wifi.last==4&&channel_retire(&iwl_request,ticket)){
            wifi.cal_done=1;
            wifi.status=wifi.cal_types==0x36?"Calibrated / offline":"Partial calibration";
            return;
        }
    }
    channel_cancel(&iwl_request,ticket);
}

#include "runtime.h"
