// QuZ firmware transport adapted from ProjectOS. Native owns all PCI, storage and DMA lifetimes.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "channels.h"
#include "../../../../core/interrupts/pci_modes.h"
int quz_bus(int);
unsigned quz_command(void);
uint64_t quz_due(unsigned ms);
int quz_event(uint64_t end);
int quz_continue(uint64_t end);
int quz_route(void);
int quz_enable_irq(void);
void quz_settle(unsigned us);
void quz_kick(void);
static const uint8_t snap[]={0xaa,0xaa,3,0,0,0};
void quz_found(const uint8_t *,unsigned,unsigned,int,int);
void quz_input(uint8_t *,unsigned);
static void quz_packet(const uint8_t *,const uint8_t *,unsigned);
const char quz_missing[]="TARGET_NOT_FOUND";
const char quz_no_ack[]="DATA_TX_FAILED";
#include "intel_wifi_boot.h"

static volatile uint8_t *base;
static uint32_t reg32(unsigned off){
    return *(volatile uint32_t *)(base+off);
}
static bool write_reg(unsigned off,uint32_t value){
    if(off>=0x4000||(off&3))return false;
    dma_publish32((volatile uint32_t *)(base+off),value);
    return true;
}
static bool update(unsigned off,uint32_t set,uint32_t clear){
    uint32_t v=reg32(off);
    return v!=~0u&&write_reg(off,(v&~clear)|set);
}
static bool ready(unsigned off,uint32_t mask,uint32_t expected){
    uint32_t v=reg32(off);
    return v!=~0u&&(v&mask)==expected;
}
// No IRQ signals the clock transition. Park once before sampling GP_CNTRL.
static bool clock_ready(unsigned request,unsigned mask,unsigned expected,unsigned us){
    if(!update(control,request,0))return false;
    quz_settle(us);
    return ready(control,mask,expected);
}
static bool claim(void){
    return update(0,0x400000,0)&&ready(0,0x400000,0x400000)&&update(0x88,32,0);
}
static bool local_address(uint8_t addr[6]){
    const unsigned regs[]={0x388,0x380};
    for(unsigned i=0;i<2;i++){
        uint32_t hi=reg32(regs[i]),lo=reg32(regs[i]+4);
        if(hi==~0u||lo==~0u||(hi&0x01000000)||!(hi|(lo&65535)))continue;
        for(unsigned j=0;j<4;j++)addr[j]=hi>>(24-8*j);
        addr[4]=lo>>8;addr[5]=lo;
        return true;
    }
    return false;
}
static uint32_t tickets[Q_COUNT];
static bool begin(unsigned id,uint64_t deadline){
    uint32_t t=channel_begin(quz_channels+id,deadline);
    if(t)tickets[id]=t;
    return t!=0;
}
static bool finish(unsigned id){
    return channel_retire(quz_channels+id,tickets[id]);
}
static BootResult rx;
static Client client;
static uint8_t reply[1514];
static unsigned bytes;
static bool claimed;

static void quz_packet(const uint8_t *frame,const uint8_t *llc,unsigned n){
    if(n<8||n>1508||!equal(llc,snap,6))return;
    uint8_t packet[1514];
    memcpy(packet,frame+4,6);memcpy(packet+6,frame+16,6);memcpy(packet+12,llc+6,n-6);
    quz_input(packet,n+6);
}
static bool restock(uint8_t *mem, uint64_t bus, BootResult *r)
{
    unsigned end = r->received & ~7u;
    if (end == r->recycled)
        return true;
    uint64_t *freeRing = (uint64_t *)(mem + freeAt);
    while (r->recycled < end)
    {
        unsigned id = little32(mem + usedAt + (r->recycled % slots) * 4) & 0xfff;
        if (!id || id > posted || !(r->completed[id / 64] & (1ull << (id % 64))))
            return false;
        r->completed[id / 64] &= ~(1ull << (id % 64));
        size_t offset = rxAt + (id - 1) * page;
        memset(mem + offset, 0, page);
        freeRing[(posted + r->recycled++) % slots] = (bus + offset) | id;
    }
    dma_release();
    return write_reg(0x1c80, (unsigned)((posted + end) % slots));
}
#include "interrupts.h"
static const char *drain_rx(uint8_t *mem,uint64_t bus,BootResult *r){
    if(!channel_active(quz_channels+Q_RX,tickets[Q_RX]))return "RX_OFFLINE";
    bool tx=r->link.pending||r->keyPending||(r->sent&&!r->txDone);
    unsigned before=r->replies;
    const char *error=quz_receive(mem,r);
    if(error)return error;
    if(tx&&!r->link.pending&&!r->keyPending&&(!r->sent||r->txDone)&&!finish(Q_TX))return "STALE_TX";
    if(before!=r->replies&&!finish(Q_CMD))return "STALE_CMD";
    return restock(mem,bus,r)?NULL:"RX_POST_FAILED";
}
static const char *next_event(uint8_t *mem,uint64_t bus,BootResult *r,uint64_t end,const char *timeout){
    if(!quz_continue(end))return timeout;
    if(r->received==r->closed){
        int rc=quz_event(end);
        if(rc!=IO_DONE)return rc==IO_TIMEOUT?timeout:"CANCELLED";
        if(quz_ack()<0)return "DEVICE_ERROR";
    }
    return drain_rx(mem,bus,r);
}
static const char *associate(uint8_t *mem, uint64_t bus, BootResult *r)
{
    while (r->sent < 2)
    {
        if (!ready(control, 0x08000000, 0x08000000))
            return "RF_KILL";
        if (!build_management(mem, bus, r))
            return "MGMT_INVALID";
        dma_release();
        uint64_t end=quz_due(750);
        if (!begin(Q_TX,end)||!write_reg(0x460, (r->queue << 16) | r->next))
        {
            --r->sent;
            return "MGMT_IO_FAILED";
        }
        for (;;)
        {
            const char *event_error = next_event(mem, bus, r, end, "MGMT_TIMEOUT");
            if (event_error) return event_error;
            if (r->txDone && r->answered)
                break;
        }
    }
    r->accepted = r->aid != 0;
    return r->accepted ? "ASSOC_ACCEPTED" : "BAD_AID";
}
static const char *exchange(uint8_t *mem, uint64_t bus, BootResult *r)
{
    if (!r->client || !r->dataQueue || !r->accepted || !r->session)
        return "WPA_STATE";
    Client *client = r->client;
    for (unsigned round = 0; round < 2; ++round)
    {
        uint64_t end=quz_due(2400);
        for (;;)
        {
            if (!r->keyPending && (round ? r->keyStep == 4 : r->keyStep == 2))
                break;
            if (!r->keyPending && client->packetBytes)
            {
                const char *error = process(client, r->local, r->peer.bssid);
                if (error)
                    return error;
                ++r->keyStep;
                size_t offset = keyData + round * page;
                uint8_t *frame = mem + offset + 24;
                frame[0] = 8;
                frame[1] = 1; // To DS
                memcpy(frame + 4, r->peer.bssid, 6);
                memcpy(frame + 10, r->local, 6);
                memcpy(frame + 16, r->peer.bssid, 6);
                memcpy(frame + 24, llc, 8);
                unsigned length = response(client, frame + 32);
                if (!length || !ready(control, 0x08000000, 0x08000000))
                    return "KEY_TX_UNAVAILABLE";
                prepare_tx(mem, bus, r, offset, length + 32, true);
                r->dataNext = (r->dataNext + 1) & 255;
                r->keyPending = true;
                dma_release();
                if (!begin(Q_TX,end)||!write_reg(0x460, (r->dataQueue << 16) | r->dataNext))
                    return "KEY_IO_FAILED";
            }
            const char *event_error = next_event(mem, bus, r, end, "KEY_TIMEOUT");
            if (event_error) return event_error;
        }
        if (r->keyPending)
            return "KEY_TX_TIMEOUT";
        if (r->keyStep != 2 * (round + 1))
            return round ? "WPA_M3_TIMEOUT" : "WPA_M1_TIMEOUT";
    }
    return NULL;
}
static const char *activate(BootResult *r)
{

    if (!r->client || !r->accepted || r->keyStep != 4 || r->keysSet != 2 || !r->dataQueue || r->keyPending)
        return "WPA_INCOMPLETE";
    // Replay counters belong to the installed keys, not a DHCP transaction.
    uint64_t rsc = 0;
    memcpy(&rsc, r->client->rsc, 6);
    for (unsigned i=0;i<16;i++)
        r->link.pn[1][i] = rsc;
    r->link.bound = true;
    return "WPA2 associated";
}
static const char *scan(uint8_t *mem, uint64_t bus, BootResult *r)
{
    if (r->major != 77 || r->minor != 0xb405f9d4)
        return "UNEXPECTED_LMAC";
    static const char *const timeouts[] = {"INIT_CFG_TIMEOUT", "NVM_COMPLETE_TIMEOUT",
                                       "NVM_READ_TIMEOUT", "SCAN_CFG_TIMEOUT", "SCAN_ACK_TIMEOUT",
                                       "ANT_TIMEOUT", "PHY_TIMEOUT", "RLC_TIMEOUT", "MAC_TIMEOUT",
                                       "BIND_TIMEOUT", "STA_TIMEOUT", "QUEUE_TIMEOUT", "SESSION_ACK_TIMEOUT",
                                       "MAC_UPDATE_TIMEOUT", "DATA_QUEUE_TIMEOUT", "PAIR_KEY_TIMEOUT", "GROUP_KEY_TIMEOUT"};
    for (unsigned idx = 0; idx < sizeof(timeouts) / sizeof(timeouts[0]); ++idx)
    {
        if (idx == 5)
        {
            if (!r->targetSize)
                return "SCAN_COMPLETE";
            if (!r->selected)
                return r->seen ? "TARGET_INCOMPATIBLE" : quz_missing;
            if (!local_address(r->local))
                return "NO_LOCAL_ADDRESS";
        }
        if (idx == 3 && !r->channels)
            return "NO_CHANNELS";
        if (idx == 11 && (!personal(&r->peer) || (r->peer.sae && !r->client)))
            return "STA_READY";
        if (!ready(control, 0x08000000, 0x08000000))
            return "RF_KILL";
        if (!build_command(mem, bus, r))
            return "CMD_INVALID";
        dma_release();
        ++r->submitted;
        uint64_t end=quz_due(idx==4?14000:2500);
        if (!begin(Q_CMD,end)||!write_reg(0x460, r->submitted))
            return "CMD_IO_FAILED";
        if (idx == 4)
            r->scanning = true;
        for (;;)
        {
            const char *event_error = next_event(mem, bus, r, end, timeouts[idx]);
            if (event_error) return event_error;
            if (r->replies == r->submitted && (idx != 1 || r->initialized) && (idx != 4 || r->scanStatus) &&
                (idx != 12 || r->session))
                break;
        }
        if (idx == 1 && !r->initialized)
            return "INIT_TIMEOUT";
        if (idx == 12 && !r->session)
            return "SESSION_TIMEOUT";
        if (idx == 12)
        {
            const char *status = associate(mem, bus, r);
            if (!r->accepted || !r->client)
                return status;
            if (!r->peer.dtim || r->peer.dtimCount >= r->peer.dtim)
                return "DTIM_MISSING";
        }
        if (idx == 14)
        {
            const char *error = exchange(mem, bus, r);
            if (error) return error;
        }
        if (idx == 4 && !r->scanStatus)
            return "SCAN_TIMEOUT";
        if (idx == 4 && !r->retry)
        {
            if (r->targetSize && !r->seen)
            {
                r->retry = true;
                r->directed = r->probeMask && local_address(r->local);
                r->scanStatus = 0;
                --idx; // Retry once after both ACK and SCAN_COMPLETE.
            }
        }
    }
    return activate(r);
}
static const char *start(uint8_t *mem,uint64_t bus,BootResult *r){
    if(!update(0x20,0x80,0))return "RESET_FAILED";
    quz_settle(6000);
    // No validated readiness interrupt for ownership or MAC access.
    // Reject an unready device without repeating a register read.
    if(!claim()||!write_reg(12,0)||!write_reg(8,~0u)||!write_reg(0x5c,6)||
       !update(0x100,0x800000,0)||!update(0x240,0xffff0000,0)||!update(0,0x80000,0)||
       !clock_ready(4,0x15,5,2500))return "INIT_NOT_READY";
    if(!ready(control,0x08000000,0x08000000))return "RF_KILL";
    if(!update(0xa8,0x800fffff,0)||!clock_ready(8,0x11,1,1500))
        return "MAC_ACCESS_UNAVAILABLE";
    if(!quz_bus(1)||!(irq_mode=quz_route()))return "IRQ_UNAVAILABLE";
    uint64_t end=quz_due(2000);
    if(!begin(Q_FW,end)||!begin(Q_RX,0))return "DMA_BUSY";
    write_reg(0x40,(uint32_t)bus);
    write_reg(0x44,0);
    if(!quz_interrupts())return "IRQ_SETUP_FAILED";
    write_reg(0x444,0x03005c44);
    write_reg(0x44c,1);
    if(!update(control,0,8))return "START_IO_FAILED";
    bool supplied=false;
    for(;;){
        if(!quz_continue(end))return "FIRMWARE_TIMEOUT";
        if(r->received==r->closed){
            if(quz_event(end)!=IO_DONE)return "FIRMWARE_WAIT_FAILED";
            int alive=quz_ack();
            if(alive<0)return "DEVICE_ERROR";
            if(!supplied&&alive){
                write_reg(0x1c80,posted);
                supplied=true;
            }
        }
        if(supplied){
            const char *result=quz_receive(mem,r);
            if(result){
                if(r->status!=0xcafe||!finish(Q_FW))return result;
                return scan(mem,bus,r);
            }
        }
    }
}
static bool stop(void){
    quz_mask();
    bool halted=update(0x20,0x200,0)&&ready(0x20,0x100,0x100);
    bool disabled=quz_bus(0)&&!(quz_command()&4);
    bool reset=update(0x20,0x80,0);
    quz_settle(6000);
    return halted&&disabled&&reset&&update(control,0,12);
}
size_t quz_size(void){return dmaBytes;}
int quz_close(void){
    quz_cancel_channels();
    bool ok=!claimed||stop();
    claimed=false;
    erase(&client,sizeof client);
    erase(&rx,sizeof rx);
    erase(reply,sizeof reply);
    bytes=0;
    return ok;
}
const char *quz_start(volatile uint8_t *regs,uint8_t *dma,const uint8_t *image,
    const uint8_t *ssid,size_t n,const uint8_t *pmk){
    Firmware fw;
    if(!parse_firmware(image,QUZ_BYTES,&fw)||!prepare(dma,(uintptr_t)(dma),image,&fw))
        return "Invalid QuZ firmware";
    base=regs;
    rx=(BootResult){0};client=(Client){0};
    if(n){
        if(!ssid||n>32)return "Invalid SSID";
        memcpy(rx.target,ssid,n);rx.targetSize=n;
        if(pmk){
            if(!quz_seed(client.snonce))return "No entropy";
            memcpy(client.pmk,pmk,32);
            rx.client=&client;
        }
    }
    if(!claim())return "Radio busy";
    claimed=true;
    const char *status=start(dma,(uintptr_t)(dma),&rx);
    for(unsigned i=0;i<rx.catalog.count;i++){
        const ScanEntry *a=rx.catalog.entries+i;
        quz_found(a->ssid,a->length,a->channel,a->privacy,a->personal);
    }
    return status;
}
const uint8_t *quz_local(void){return rx.link.bound?rx.local:NULL;}
int quz_queue(const uint8_t *frame,unsigned n){
    if(!rx.link.bound||bytes||n<14||n>sizeof reply)return 0;
    memcpy(reply,frame,n);
    bytes=n;
    quz_kick();
    return 1;
}
// Freeze the RX tail at expiry. Later arrivals must not extend the wait.
int quz_rx_drained(uint32_t *cutoff){
    if(!*cutoff)*cutoff=rx.closed;
    return (int32_t)(rx.received-*cutoff)>=0;
}
const char *quz_dispatch(uint8_t *mem,int irq,uint64_t now){
    uint64_t bus=(uintptr_t)(mem);
    if(!rx.link.bound)return "QuZ offline";
    if(irq&&quz_ack()<0)return "QuZ device error";
    if(irq||rx.received!=rx.closed){
        const char *error=drain_rx(mem,bus,&rx);
        if(error)return error;
        if(rx.received!=rx.closed)quz_kick();
    }
    if(channel_expired(quz_channels+Q_TX,now)){
        quz_cancel_channels();
        rx.link.bound=false;
        bytes=0;
        return "QuZ TX timeout";
    }
    if(bytes&&!rx.link.pending){
        memset(mem+ipData,0,page);
        uint8_t *frame=mem+ipData+24;
        frame[0]=8;frame[1]=0x41;
        memcpy(frame+4,rx.peer.bssid,6);memcpy(frame+10,rx.local,6);memcpy(frame+16,reply,6);
        memcpy(frame+24,snap,6);memcpy(frame+30,reply+12,bytes-12);
        prepare_tx(mem,bus,&rx,ipData,bytes+18,true);
        rx.dataNext=(rx.dataNext+1)&255;
        bytes=0;rx.link.pending=true;
        dma_release();
        if(!begin(Q_TX,quz_due(750))||!write_reg(0x460,(rx.dataQueue<<16)|rx.dataNext))return "QuZ transmit failed";
    }
    return NULL;
}
