// Intel 8265 PCIe, first generation flow handler.
// Probe enables register decode only. Initialization and passive scans are explicit.
#include "firmware.h"
extern int ws_read_firmware(unsigned char *dst,unsigned len);
enum {
    IWL_FW_PAGES=(IWL_SIZE+4095)/4096, IWL_RX_LOG=8, IWL_RX_PAGES=1u<<IWL_RX_LOG,
    IWL_RX=1+IWL_TRANSFER/4096, IWL_KW=IWL_RX+IWL_RX_PAGES, IWL_TX=IWL_KW+1, IWL_QUEUES=31,
    IWL_TFD_PAGES=256*128/4096, IWL_BC=IWL_TX+IWL_QUEUES*IWL_TFD_PAGES,
    IWL_PAGE_BASE=IWL_BC+(IWL_QUEUES+3)/4, IWL_FRAMES=IWL_PAGE_BASE+41, IWL_DMA_PAGES=IWL_FRAMES+8
};
_Static_assert(IWL_RX_PAGES*4<=1024,"Status must follow the descriptor ring");
// Keep generations across scan resets. Firmware staging and command TX
// share the same 32 pages and therefore the same exclusive channel.
static EngineChannel iwl_request,iwl_rx,iwl_tx,iwl_pages;
static void iwl_cancel(void){
    wifi.response=wifi.deferred=NULL;
    channel_cancel(&iwl_request,channel_ticket(&iwl_request));
    channel_cancel(&iwl_rx,channel_ticket(&iwl_rx));
    channel_cancel(&iwl_tx,channel_ticket(&iwl_tx));
    channel_cancel(&iwl_pages,channel_ticket(&iwl_pages));
}
static void iwl_stopped(void){
    channel_quiesce(&iwl_request);
    channel_quiesce(&iwl_rx);
    channel_quiesce(&iwl_tx);
    channel_quiesce(&iwl_pages);
}
#define IW(off) (*(volatile UINT32 *)(wifi.regs+(off)))
static int iwl_probe(Device *d){
    wifi.regs=device_mapping(d,0,8192,1);
    if(!wifi.regs){wifi.status="Registers unavailable";return 0;}
    wifi.rev=IW(0x28);wifi.rf=IW(0x9c);
    if(wifi.rev==~0u||IW(0x24)==~0u){wifi.regs=NULL;wifi.status="Device asleep";return 0;}
    wifi.blocked=!(IW(0x24)&(1u<<27));
    wifi.status=wifi.blocked?"Radio blocked":"Controller detected";
    return 1;
}
static int iwl_wait(unsigned reg,unsigned mask,unsigned value,unsigned ms){
    RegisterCheck r={wifi.regs+reg,mask,value,4,0};
    return register_match(&r,&wifi,ticks_ms(ms),ticks_us(20));
}
static void wifi_quiesce(void){
    if(!wifi.owned)return;
    iwl_cancel();
    wifi.scanning=0;
    int idle=0;
    Device *d=radio_device;
    if(pci_read(d->key,0)==d->id){
        if(IW(0x20)!=~0u){
            IW(12)=0;
            IW(0x20)|=512;
            idle=iwl_wait(0x20,256,256,50);
        }
        pci_write16(d->key,4,pci_read(d->key,4)&~4u);
        if(pci_read(d->key,4)&4)idle=0;
        if(!radio_irq_stop())idle=0;
        if(IW(0x20)!=~0u){IW(0x20)|=128;io_settle(&wifi,ticks_ms(6));}
    }
    wifi.owned=0;
    // Never recycle pages after an unconfirmed DMA stop.
    if(idle&&radio_release())iwl_stopped();
}
static UINT32 iwl_peripheral(unsigned reg){
    IW(0x448)=0x03000000|(reg&0xfffff);
    return IW(0x450);
}
static void iwl_write_peripheral(unsigned reg,unsigned value){
    IW(0x444)=0x03000000|(reg&0xfffff);
    IW(0x44c)=value;
}
static void iwl_queues(UINT32 base){
    // Keep all scheduler FIFOs inactive and give every queue an empty
    // 256-entry descriptor ring. The service channel is independent.
    iwl_write_peripheral(0xa02c10,0);
    IW(0x197c)=(base+IWL_KW*4096)>>4;
    for(unsigned q=0;q<IWL_QUEUES;q++){
        unsigned reg=q<16?0x19d0+4*q:q<20?0x1bf0+4*(q-16):0x1b20+4*(q-20);
        IW(reg)=(base+(IWL_TX+IWL_TFD_PAGES*q)*4096)>>8;
    }
    iwl_write_peripheral(0xa02da8,iwl_peripheral(0xa02da8)|0x40001);
}
static int iwl_claim(void){
    if(IW(0)==~0u)return 0;
    IW(0)|=0x400000;
    if(!iwl_wait(0,0x400000,0x400000,5))return 0;
    IW(0x88)|=32; // OS alive
    return 1;
}
static void iwl_settle(void){
    io_settle(&wifi,ticks_us(2));
}
static int iwl_radio_on(void){
    wifi.control=IW(0x24);
    if(wifi.control==~0u){wifi.status="Controller inaccessible";return 0;}
    wifi.blocked=!(wifi.control&(1u<<27));
    if(wifi.blocked)wifi.status="Radio blocked";
    return !wifi.blocked;
}
// Work one page at a time. The adapter gets the descriptor only after
// the complete range is ready. A null source clears freshly allocated DMA.
static void iwl_stage(UINT8 *dst,const UINT8 *src,unsigned bytes){
    while(bytes){
        unsigned n=bytes>4096?4096:bytes;
        if(src){cp(dst,src,n);src+=n;}
        else zero(dst,n);
        dst+=n;bytes-=n;
        if(bytes&&io_checkpoint)io_checkpoint(&wifi);
    }
}
static int iwl_rx_start(void){
    UINT32 ticket=channel_begin(&iwl_rx,0);
    unsigned posted=IWL_RX_PAGES-8;
    if(!ticket||!channel_post_n(&iwl_rx,ticket,posted-1))return 0;
    IW(0x1bc8)=posted;
    return 1;
}
static __attribute__((cold)) int iwl_ready(unsigned phy){
    if(wifi.owned||wifi.dma||!wifi.regs||!device_dma_ready()||!clock_ready)return 0;
    if(!iwl_radio_on())return 0;
    Device *d=radio_device;
    if(!d->msi||!device_irq_available(d,NULL)){
        wifi.status="MSI unavailable";return 0;
    }
    if(IW(12)){wifi.status="Controller busy";return 0;}
    wifi.attempted=1;
    if(!iwl_claim()){wifi.status="Ownership unavailable";return 0;}
    // Reset invalidates the original ownership handshake. The 8265
    // requires 5-6 ms before requesting ownership and starting its clocks.
    IW(0x20)|=128;io_settle(&wifi,ticks_ms(6));
    if(!iwl_claim()){wifi.status="Post-reset ownership failed";return 0;}
    wifi.owned=1;
    IW(0x100)|=0x800000;IW(0x240)|=0xffff0000;IW(0)|=0x80000;
    IW(0x3c)|=2; // avoid L0s during transfers
    IW(0x24)|=4;iwl_settle();
    if(!iwl_wait(0x24,1,1,25)){wifi.status="Clock timeout";return 0;}
    if(!iwl_claim()){wifi.status="Firmware ownership failed";return 0;}
    IW(12)=0;IW(8)=~0u;IW(16)=~0u;
    if(!iwl_radio_on())return 0;
    IW(0x5c)=2;IW(0x5c)=4;
    IW(0x24)|=8;iwl_settle();
    if(!iwl_wait(0x24,17,1,20)){wifi.status="MAC access timeout";return 0;}
    // Radio type, stepping and dash are supplied by the image's PHY SKU.
    IW(0)=(IW(0)&~0xff0fu)|(wifi.rev&15)|((phy&3)<<10)|((phy&12)<<12)|((phy&48)<<8);
    IW(12)=0;IW(8)=~0u;IW(16)=~0u;
    wifi.dma=dma_pages(d->key,IWL_DMA_PAGES);
    if(!wifi.dma){wifi.status="No DMA32 pages";return 0;}
    iwl_stage(wifi.dma,NULL,IWL_DMA_PAGES*4096);
    UINT32 base=(UINTN)wifi.dma,*desc=(void*)wifi.dma;
    // The descriptor and staging pages precede the receive pages. Leave
    // eight entries unposted, including the required empty ring slot.
    for(unsigned i=0;i<IWL_RX_PAGES;i++)desc[i]=(base+IWL_RX*4096+4096*i)>>8;
    fence();
    IW(0x1c00)=0;IW(0x1c08)=0;IW(0x1c10)=0;IW(0x1bcc)=0;IW(0x1bc8)=0;
    IW(0x1bc4)=base>>8;IW(0x1bc0)=(base+1024)>>4;
    pci_write16(d->key,4,pci_read(d->key,4)|6);
    if(!device_irq_start(d,VECTOR_WIFI,0,&wifi.irq)){wifi.status="MSI setup failed";return 0;}
    IW(0x1c00)=0x80001114|(IWL_RX_LOG<<20);
    wifi.regs[4]=0x40; // RX interrupt coalescing, byte access only
    if(!iwl_rx_start()){wifi.status="RX queue busy";return 0;}
    iwl_queues(base);
    IW(0xa8)|=0x800fffff; // 8265 shadow register support
    IW(8)=~0u;IW(16)=~0u;
    IW(12)=1u<<27; // service-channel completion only during the first image
    IW(0x5c)=2;IW(0x5c)=2;
    // Release the internal CPUs to the adapter's own secure boot ROM.
    iwl_write_peripheral(0xa030b4,0x01010101); // WFPM diagnostic sentinel
    iwl_write_peripheral(0x300c,1u<<24);
    return 1;
}
static int iwl_dma_done(void *unused){
    (void)unused;
    unsigned bits=IW(8);
    if(bits&0x22000000){wifi.csr=bits;return IO_FAILED;}
    return !!(bits&0x08000000);
}
static int iwl_chunk(unsigned address,const UINT8 *src,unsigned n){
    if(!channel_live(&iwl_rx)||!n||n>IWL_TRANSFER)return 0;
    UINT32 ticket=channel_begin(&iwl_request,0);
    if(!ticket)return 0;
    iwl_stage(wifi.dma+4096,src,n);
    if(!channel_active(&iwl_request,ticket))return 0;
    fence();
    IW(0x1e20)=0;
    IW(0x19c8)=address;
    IW(0x1948)=(UINTN)(wifi.dma+4096);IW(0x194c)=n;
    IW(0x1e28)=0x101003;
    if(!channel_arm(&iwl_request,channel_deadline(ticks(),ticks_ms(50))))return 0;
    dma_publish32(&IW(0x1e20),0x80100000);
    if(io_irq_probe(iwl_dma_done,NULL,&wifi,&wifi_irqs,WAKE_WIFI,iwl_request.end)!=IO_DONE){
        channel_cancel(&iwl_request,ticket);return 0;
    }
    IW(8)=0x08000000;IW(16)=3;
    (void)IW(8); // flush acknowledgements before reusing the stage
    if(!channel_retire(&iwl_request,ticket))return 0;
    wifi.loaded+=n;return 1;
}
// LMPM_CHICK is a peripheral register, addressed via the 8265 HBUS
// 20-bit address window with a four-byte transfer width.
static int iwl_transfer(unsigned addr,const UINT8 *src,unsigned n){
    if(addr<0x40000||addr>=0x58000)return iwl_chunk(addr,src,n);
    UINT32 bank=iwl_peripheral(0xa01ff8);
    if(bank==~0u||bank==0x5a5a5a5a)return 0;
    iwl_write_peripheral(0xa01ff8,bank|1);
    int ok=iwl_chunk(addr,src,n);
    iwl_write_peripheral(0xa01ff8,bank);
    return ok;
}
#include "commands.h"
static int iwl_alive(void *ctx){
    unsigned count;
    if(!iwl_rx_head(&count))return IO_FAILED;
    while((wifi.events&255)!=count){
        const UINT8 *p=wifi.dma+IWL_RX*4096+4096*(wifi.events&255);
        if(!iwl_recycle())return IO_FAILED;
        unsigned len=iwl_le(p)&0x3fff;
        if(len<8||len>4092)continue;
        wifi.last=u16le(p+4);
        if(p[4]==1&&p[5]<=1&&u16le(p+8)==0xcafe){
            *(const UINT8 **)ctx=p;return IO_DONE;
        }
    }
    return IO_PENDING;
}
static __attribute__((cold)) int iwl_boot(const IwlBundle *fw){
    if(!iwl_ready(fw->phy))return 0;
    const IwlImage *image=wifi.runtime?&fw->runtime:&fw->init;
    UINT64 deadline=channel_deadline(ticks(),hz*2);
    for(unsigned cpu=0;cpu<2;cpu++){
        for(unsigned i=0;i<image->count[cpu];i++){
            const IwlSection *p=image->part[cpu]+i;
            for(unsigned sent=0;sent<p->length;){
                unsigned addr=p->address+sent;
                unsigned n=iwl_chunk_size(addr,p->length-sent);
                if(!tick_before(ticks(),deadline)||!iwl_transfer(addr,p->bytes+sent,n)){wifi.status="Firmware DMA failed";return 0;}
                sent+=n;
            }
            IW(0x1af0)|=((2u<<i)-1)<<(cpu*16);
        }
        IW(12)=0xba00008b;
        IW(0x1af0)=cpu?~0u:0xffff;
    }
    if(!iwl_radio_on())return 0;
    // Hold the MAC request until we finish reading INIT notifications.
    const UINT8 *p=NULL;
    int rc=io_irq_probe(iwl_alive,&p,&wifi,&wifi_irqs,WAKE_WIFI,channel_deadline(ticks(),2*hz));
    if(rc==IO_DONE){
        unsigned len=iwl_le(p)&0x3fff;
        if(wifi.runtime){
            wifi.runtime_alive=1;
            wifi.status="Runtime ALIVE / bad scheduler";
            if(len>=72&&iwl_scheduler(iwl_le(p+48)))iwl_runtime(fw);
            return 1;
        }
        wifi.alive=1;wifi.status="INIT firmware responded";
        if(len>=72&&fw->dqa){
            iwl_inventory(iwl_le(p+48));
            if(wifi.replies==3)iwl_calibrate(fw);
        }
        return 1;
    }
    if(rc==IO_FAILED)return 0;
    wifi.control=IW(0x24);
    iwl_settle();
    if(iwl_wait(0x24,17,1,20)){
        wifi.cpu1=iwl_peripheral(0xa01e30);
        wifi.cpu2=iwl_peripheral(0xa01e34);
        wifi.readptr=IW(0x1bcc);wifi.writeptr=IW(0x1bc8);
    }
    if(!(wifi.csr&0x22000000))wifi.status=wifi.runtime?"No runtime response":"No INIT response";
    return 0;
}
static __attribute__((cold)) void wifi_install(UINT8 *b,int start){
    static const UINT8 sha[32]={0x13,0x36,0xaf,0xcd,0x02,0x8e,0xd0,0x94,0xd1,0xfe,0x33,0x89,0x3c,0x84,0xc2,0x73,
        0xbb,0x57,0x11,0xbe,0x52,0x97,0x00,0x40,0x34,0x4a,0x75,0xa1,0x2f,0x27,0x6d,0x56};
    IwlBundle fw;
    if(!firmware_sha256(b,IWL_SIZE,sha)||!iwl_parse(&fw,b,IWL_SIZE)){
        wifi.status="Invalid firmware file";return;
    }
    wifi.verified=1;wifi.status="Firmware verified";
    if(!start||wifi.attempted)return;
    wifi.cal=(void *)(UINTN)pages_get(16,0);
    if(!wifi.cal){wifi.status="Calibration memory unavailable";return;}
    iwl_boot(&fw);
    wifi_quiesce();
    if(wifi.cal_done&&wifi.cal_types==0x36&&!wifi.dma&&wifi.cal_count<=28){
        wifi.runtime=1;
        wifi.init_bytes=wifi.loaded;wifi.init_events=wifi.events;
        wifi.offset=wifi.commands=wifi.events=wifi.csr=wifi.last=0;
        wifi.status="Starting runtime";
        iwl_boot(&fw);
        if(!wifi.scanning)wifi_quiesce();
    }
    pages_put((UINTN)wifi.cal);wifi.cal=NULL;
}
static __attribute__((cold)) void wifi_prepare(int start){
    if(radio_closing)return;
    if(wifi.attempted){
        if(start<WIFI_SCAN)return;
        zero((UINT8 *)&wifi,sizeof wifi);
        if(!iwl_probe(radio_device))return;
    }
    wifi.want_scan=start>=WIFI_SCAN;
    wifi.verified=0;
    wifi.status="Reading firmware";
    UINT8 *b=(void *)(UINTN)pages_get(IWL_FW_PAGES,0);
    if(!b){wifi.status="Firmware memory unavailable";return;}
    int rc=ws_read_firmware(b,IWL_SIZE);
    if(rc)wifi.status=rc==2?"Firmware file missing":rc==4?"Storage busy":"Invalid firmware file";
    else if(!radio_closing){
        wifi.status="Verifying firmware";
        wifi_install(b,start);
    }
    pages_put((UINTN)b);
}
static void wifi_install_scan(void){wifi_prepare(WIFI_SCAN);}
static __attribute__((cold)) void iwl_load(int start){
    if(!radio_device||!wifi.regs||wifi.owned||wifi.dma||radio_busy()||io_busy(&wifi))return;
    if(start==WIFI_UI_SCAN){
        wifi.status=task_start(&radio_task,&wifi,wifi_install_scan)?
            "Reading firmware":"Radio task unavailable";
        return;
    }
    io_lock(&radio_control);
    wifi_prepare(start);
    io_unlock(&radio_control);
}
#include "station.h"
#include "scan.h"
#undef IW
