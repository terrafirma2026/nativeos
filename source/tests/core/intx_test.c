// Synthetic MP configuration, no PCI ports or physical MMIO.
#include <assert.h>
#include <stdio.h>
#include <efi.h>
#include <efilib.h>
#include "network/wire.h"
#include "filesystem/volume.h"
#include "platform/acpi.h"
#include "drivers/pci/pin.h"
#include "core/interrupts/vectors.h"
#include "core/interrupts/pci_modes.h"
#include "core/interrupts/intx_source.h"
#include "core/cpu/page.h"

typedef struct {UINT32 key,id,msi,msix;} Device;
typedef struct {int complete,msi,msix;} PciCaps;
static Device devices[]={{0x80021800,1},{0x80022000,2}};
static int clock_ready;
static int inactive,armed,released;
static int device_irq_available(const Device *d,void *caps){
    assert(d==devices+1&&!caps);return inactive;
}
static int device_messages(Device *d,UINT16 v,unsigned n,int allow_msi){
    assert(allow_msi);
    if(v==VECTOR_USB){
        assert(d==devices+1);
        return n?IRQ_MSIX:IRQ_MSI;
    }
    assert(d==devices&&v==VECTOR_WIFI&&n==2);return IRQ_NONE;
}
static int device_interrupts(Device *d,unsigned mode,unsigned slots,int enable){
    assert(d==devices+1);
    return enable?mode==armed:released;
}
static unsigned device_count=2;
static struct {int allows;} dma_guard;
static struct {int pci_incomplete;} hardware;
static UINT32 cfg[2][16],regs[256];
static _Alignas(8) UINT32 worker[256],*speed_pages[]={worker};
static int worker_online(unsigned k){return k==1;}
#include "core/cpu/topology.h"
static CpuTopology cpu_topology={.count=2,.location={[1]={.hardware_id=7}}};
static UINT32 pci_read(UINT32 key,unsigned off){return cfg[key==devices[1].key][off/4];}
static void pci_write16(UINT32 key,unsigned off,UINT16 v){cfg[key==devices[1].key][off/4]=v;}
static PciCaps pci_caps(UINT32 key){Device d=devices[key==devices[1].key];return (PciCaps){1,d.msi,d.msix};}
enum {MT_UC,mapping_types};
static int span_type(int m,UINT32 base,unsigned len){
    assert(m==mapping_types&&base==0xfec00000&&len==4096);return MT_UC;
}
#define pin_read(io,r) (regs[r])
#define pin_write(io,r,v) ((regs[r]=(v)),1)
#include "core/interrupts/intx.h"
#include "core/interrupts/routes.h"
static volatile UINT64 usb_irqs;
static volatile UINT32 usb_notices[3];
#include "drivers/usb/xhci/irq.h"

static void shared(UINT8 *table){
    volatile UINT32 notices=0;
    IntxSource a={.pending=&notices,.bit=2},b={0};
    volatile UINT64 rx=0,usb=0;
    volatile UINT32 cause=1,mask=1,iman=2;
    mp_table=table;
    cfg[0][0]=1;cfg[1][0]=2;
    cfg[0][15]=2<<8;cfg[1][15]=1<<8;
    cfg[0][1]=0x406;cfg[1][1]=6;
    regs[1]=23<<16;regs[50]=regs[52]=PIN_MASK;
    worker[AP_ACK/4]=1;
    worker[AP_ID/4]=worker[AP_EXPECTED_ID/4]=7;
    assert(!intx_claim(devices,&a,0,&rx,&cause,&mask)); // unmanaged live peer
    cfg[1][1]|=0x400;
    assert(!irq_prepare(devices,VECTOR_WIFI,2,&a,&rx,&cause,&mask));
    clock_ready=1;
    devices[0].msix=64;
    assert(!irq_prepare(devices,VECTOR_WIFI,2,&a,&rx,&cause,&mask)&&!a.io);
    devices[0].msix=0;
    unsigned wifi=irq_prepare(devices,VECTOR_WIFI,2,&a,&rx,&cause,&mask);
    assert(wifi==IRQ_INTX&&irq_arm(devices,&wifi,2,&a));
    assert(!intx_claim(devices+1,&b,1,&usb,&iman,&iman)); // different owner
    unsigned host=irq_prepare(devices+1,VECTOR_USB,1,&b,&usb,&iman,&iman);
    assert(host==IRQ_INTX&&irq_arm(devices+1,&host,1,&b));
    assert(intx_dispatch(intx_bsp)&&rx==1&&!usb&&!mask&&iman==2);
    assert(notices==2&&!intx_dispatch(intx_bsp)); // already masked
    notices=0;
    mask=1;iman=3;
    assert(intx_dispatch(intx_bsp)&&notices==2&&rx==2&&usb==1&&!mask&&!iman);
    // An installed driver and xHCI share the pin with different sinks.
    assert(irq_stop(devices,&wifi,&a));
    volatile UINT32 bits=0;
    a.pending=&bits;a.bit=4;
    assert(irq_route(devices,VECTOR_MODULE,0,0,&wifi,&a,NULL,&cause,&mask));
    mask=1;iman=3;
    assert(intx_dispatch(intx_bsp)&&bits==4&&!mask&&usb==2&&!iman);
    cfg[0][0]=~0u;
    assert(irq_stop(devices,&wifi,&a)&&!wifi&&regs[50]==PIN_LOW);
    mask=1;iman=3;
    assert(intx_dispatch(intx_bsp)&&usb==3&&rx==2&&mask);
    assert(irq_stop(devices+1,&host,&b)&&!host&&regs[50]==PIN_MASK&&!intx_dispatch(intx_bsp));
    assert(intx_claim(devices+1,&b,0,&usb,&iman,&iman)&&intx_enable(&b));
    assert(intx_bsp==&b&&b.next==&a&&!a.next);
    assert(intx_release(&b));
    Device *d=devices+1;
    d->msix=64;d->msi=80;
    cfg[1][1]=0x100402; // Host is fenced until its DMA domain is attached.
    armed=IRQ_MSI;
    assert(!usb_irq_start(0,d,&host,&b,&iman)&&host==IRQ_MSIX&&!b.io);
    released=1;
    assert(usb_irq_stop(d,&host,&b)&&!host);
    assert(usb_irq_start(0,d,&host,&b,&iman)&&host==IRQ_MSI);
    assert(usb_irq_stop(d,&host,&b));
    armed=IRQ_NONE;
    assert(!usb_irq_start(0,d,&host,&b,&iman)&&!host&&!b.io);
    inactive=1;
    assert(usb_irq_start(0,d,&host,&b,&iman)&&host==IRQ_INTX);
    iman=3;
    assert(intx_dispatch(intx_bsp)&&usb_notices[0]==1&&usb_irqs==1&&!iman);
    assert(usb_irq_stop(d,&host,&b)&&!host&&!b.io);
    d->msix=d->msi=0;cfg[1][1]=0x406;
    table[75]=18;cfg[0][0]=1;cfg[0][1]=0x406;
    IntxSource remote={0};
    worker[AP_ID/4]=worker[AP_EXPECTED_ID/4]=9;
    assert(irq_target(1)==255&&irq_target(2)==255);
    worker[AP_ID/4]=worker[AP_EXPECTED_ID/4]=0;
    assert(!intx_claim(devices,&remote,1,&rx,&cause,&mask)&&regs[50]==PIN_MASK);
    worker[AP_ID/4]=worker[AP_EXPECTED_ID/4]=7;
    assert(intx_claim(devices,&remote,1,&rx,&cause,&mask)&&intx_enable(&remote));
    assert(regs[51]==7u<<24&&regs[50]==PIN_LOW);
    assert(!intx_dispatch(intx_bsp)&&intx_dispatch(*(IntxSource **)(worker+AP_INTX_HEAD/4)));
    remote.active=2;
    assert(!intx_release(&remote)&&remote.io&&regs[50]==PIN_LOW);
    remote.active=1;
    assert(rx==3&&intx_release(&remote)&&regs[50]==PIN_MASK&&!regs[51]);
    intx_bsp=NULL;
}

int main(void){
    UINT8 t[76]={[4]=68,[34]=3,
        [44]=1,2,'P','C','I',' ',' ',' ',
        [52]=2,3,0x20,1,0,0,0xc0,0xfe,
        [60]=3,0,15,0,2,13,3,17,
        [68]=3,0,15,0,2,16,3,17};
    unsigned input=0,key=0x80021800;
    assert(pin_target(t,key,2,&input)==0xfec00000&&input==17);
    assert(!pin_target(t,key,0,&input)&&!pin_target(t,key,1,&input));
    assert(!pin_target(t,key+65536,2,&input));
    t[4]=76;t[34]=4;
    assert(pin_target(t,key,2,&input)==0xfec00000&&input==17);
    t[70]=5;assert(!pin_target(t,key,2,&input));
    t[70]=15;t[72]=0;assert(!pin_target(t,key,2,&input));
    t[72]=2;shared(t);
    t[75]=18;
    assert(pin_target(t,key,2,&input)==0xfec00000);
    t[62]=5;assert(!pin_target(t,key,2,&input)); // active high, edge-triggered
    t[62]=0;t[55]=0;assert(!pin_target(t,key,2,&input));
    t[55]=1;t[34]=3;assert(!pin_target(t,key,2,&input));
    t[34]=4;t[4]=75;assert(!pin_target(t,key,2,&input));
    puts("PASS INTx shared sources, pending mask, peer removal, last restore, core ownership and invalid maps");
}
