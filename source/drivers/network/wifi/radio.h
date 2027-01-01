// One selected adapter owns the station and its PCI function.
typedef struct {
    unsigned id;
    const char *name;
    int (*probe)(Device *);
    void (*load)(int);
    int (*join)(const UINT8 *,UINTN,const UINT8 *);
    void (*stop)(void);
    int (*send)(const UINT8 *,unsigned);
    void (*service)(void);
} RadioDriver;
static const RadioDriver *radio;
static Device *radio_device;
#ifdef __i386__
static IntxSource radio_pin;
#else
static IntxSource radio_pin={.pending=&io_notices,.bit=1u<<WAKE_WIFI};
#endif
static int radio_cancel;
#include "networks.h"
#include "../../../core/dma.h"
extern int firmware_sha256(const UINT8 *,UINTN,const UINT8 *);
#include "quz/channels.h"
static struct {
    volatile UINT8 *regs;
    UINT8 *dma;
    unsigned rev,rf,blocked,irq,owned,verified,alive,loaded,events,last,csr,attempted;
    unsigned cpu1,cpu2,readptr,writeptr,control;
    unsigned scd,commands,replies,nvm,txant,rxant,channels[2],nvm_status,seq,section,bytes,pkt_len;
    unsigned offset,cal_count,cal_bytes,cal_types,cal_done;
    UINT8 *cal;
    unsigned cal_used,record[64],runtime,runtime_alive,runtime_ok,ack,init_events,init_bytes;
    const UINT8 *response,*deferred;
    UINT64 permitted,scan_end,next,seen;
    unsigned stamp,quota_v2,dynamic_quota;
    unsigned want_scan,scanning,profile,scan_status,scan_channels,scan_frames,rx_channel;
    const char *status;
} wifi={.status="No supported radio"};
// UI scans own the radio task from the initial read through startup.
// A console task already has a resumable stack and holds radio_control
// over the same sequence. Neither may drain the other's receive ring.
static IoTask radio_task;
static IoMutex radio_control;
static int radio_closing;
static int radio_idle(void *unused){
    (void)unused;
    return !radio_task.run&&!io_locked(&radio_control);
}
static inline int radio_busy(void){return radio_closing||!radio_idle(NULL);}
static int radio_is_quz(void){return radio_device&&radio_device->id==QUZ_PCI;}
static int radio_irq_stop(void){
    return irq_stop(radio_device,&wifi.irq,&radio_pin);
}
// The transport must prove the controller is idle before releasing its map.
static int radio_release(void){
    if(wifi.dma&&!pages_put((UINTN)wifi.dma)){
        wifi.status="Radio DMA release unconfirmed. Reboot required";return 0;
    }
    wifi.dma=NULL;return 1;
}
#include "iwl8265.h"
#include "quz/native.h"
static int radio_owns(const Device *d){
    return d&&radio_device&&radio_device->key==d->key;
}
static int radio_bind(const RadioDriver *driver,Device *d){
    if(radio_device||d->id!=driver->id||(d->class_rev>>8)!=0x028000||!driver->probe(d))return 0;
    radio=driver;
    radio_device=d;
    return 1;
}
static void wifi_probe(void){
    static const RadioDriver drivers[]={
        {0x24fd8086,"Intel 8265",iwl_probe,iwl_load,sta_select,wifi_quiesce,sta_send,wifi_service},
        {QUZ_PCI,"Intel QuZ",quz_probe,quz_load,quz_join,quz_stop,quz_queue,quz_service},
    };
    if(radio_device)return;
    for(Device *d=pci_first(PCI_NETWORK);d;d=pci_next(d)){
        if((d->class_rev>>8)!=0x028000)continue;
        for(unsigned j=0;j<sizeof drivers/sizeof drivers[0];j++){
            if(radio_bind(drivers+j,d))return;
        }
    }
}
static void wifi_load(int start){
    if(radio&&!radio_cancel&&!radio_busy()&&!power_pending)radio->load(start);
}
int lab_wifi_join(const UINT8 *name,UINTN size,const UINT8 *pmk){
    return radio&&!radio_cancel&&!power_pending&&!radio_busy()&&radio->join(name,size,pmk);
}
int lab_wifi_select(const UINT8 *name,UINTN size){return lab_wifi_join(name,size,NULL);}
static void radio_disconnect(void){
    if(!radio||radio_closing)return;
    if(!radio_idle(NULL)){radio_cancel=1;io_signal(&io_slots[WAKE_WIFI]);return;}
    radio_cancel=0;
    sta_stop("Disconnected");
}
static void radio_stop(void){
    if(radio_closing)return;
    radio_closing=1;
    sta_stop("Radio offline");
}
