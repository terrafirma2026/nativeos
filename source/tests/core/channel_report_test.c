// The local and SSH DMA commands share the same foreground snapshot.
// No controller, register mapping or task scheduler is required to read it.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "core/dma.h"
#include "services/reports/format.h"
enum { USB_AUDIO=1 };
typedef struct { EngineChannel channel; } Endpoint;
typedef struct { unsigned cls;Endpoint ep0,rx,tx; } XSlot;
typedef struct { Endpoint command;unsigned used;XSlot *slots_used[2]; } XHost;
static struct { EngineChannel lease; } nv_io,nv_peer;
static EngineChannel eth_rx,eth_tx,iwl_rx,iwl_tx,iwl_request,iwl_pages;
static struct { EngineChannel channel[2]; } hd;
static struct { EngineChannel flip; } gpu;
static XHost xhosts[1];
static unsigned xhost_count;
#include "drivers/network/wifi/quz/channels.h"
EngineChannel quz_channels[Q_COUNT];
static int quz_selected;
static int radio_is_quz(void){return quz_selected;}
#include "services/reports/channels.h"

static char buffer[1024];
static void snapshot(const char *storage){
    Report r={(unsigned char *)buffer,0,sizeof buffer};
    channel_report(&r,storage);
    assert(r.n<sizeof buffer);
    buffer[r.n]=0;
}
static int retire(unsigned i){return i==0;}
int main(void){
    snapshot("SATA (AHCI)");
    assert(strstr(buffer,"  SATA (AHCI)  0 / 0\r\n")&&!strstr(buffer,"NVMe"));
    assert(!strstr(buffer,"Loadable")&&!strstr(buffer,"VT-d")&&!strstr(buffer,"Drivers"));
    dma_guard.mode="VT-d / identity checks";
    dma_guard.denied=2;dma_guard.last=0x80012300;
    assert(channel_begin(&eth_rx,0));
    XSlot audio={.cls=USB_AUDIO};
    xhost_count=1;xhosts[0].used=2;xhosts[0].slots_used[1]=&audio;
    assert(channel_begin(&audio.tx.channel,0));
    snapshot("NVMe");
    assert(strstr(buffer,"VT-d / identity checks | denied 2 | last PCI 0123"));
    assert(strstr(buffer,"  NVMe  0 / 0\r\n"));
    assert(strstr(buffer,"  Ethernet  1 / 0\r\n")&&strstr(buffer,"  USB ISO  1 / 0\r\n"));
    assert(strstr(buffer,"  Scanout  0 / 0\r\n")&&!strstr(buffer,"Loadable"));
    dma_guard.mode="VT-d / Native";
    dma_guard.retire=retire;dma_guard.mapped=32;dma_guard.failed=1;dma_guard.lost=1;
    snapshot("NVMe");
    assert(strstr(buffer,"VT-d / Native | fault, mappings pinned | mapped pages 32"));
    assert(strstr(buffer,"lost devices 1 (buffers pinned)"));
    unsigned char dst[sizeof buffer];
    for(unsigned i=0;i<=strlen(buffer);i++){
        Report r={dst,0,i};
        dst[i]=0xaa;
        channel_report(&r,"NVMe");
        assert(r.n==i&&!memcmp(dst,buffer,i)&&dst[i]==0xaa);
    }
    assert(channel_begin(&iwl_rx,0));
    snapshot("NVMe");
    assert(strstr(buffer,"  Wi-Fi  1 / 0"));
    quz_selected=1;
    assert(channel_begin(quz_channels+Q_RX,0));
    assert(channel_begin(quz_channels+Q_TX,10));
    snapshot("NVMe");
    assert(strstr(buffer,"  Wi-Fi  2 / 0"));
    quz_cancel_channels();
    snapshot("NVMe");
    assert(strstr(buffer,"  Wi-Fi  0 / 2"));
    quz_idle_channels();
    snapshot("NVMe");
    assert(strstr(buffer,"  Wi-Fi  0 / 0"));
    puts("PASS DMA report for core channels and short buffers");
    return 0;
}
