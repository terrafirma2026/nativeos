// A single progressive BGR24 snapshot. Reserve the receiver's full raster
// envelope even for 720p, since a source may change mode mid-transfer.
#include "core/dma.h"
enum { CAP_IRQ=211, CAP_LINE=256, CAP_IDLE=128, CAP_ERROR=0x67,
       CAP_BYTES=4096*2160*3, CAP_PAGES=(CAP_BYTES+64+4095)/4096 };
static struct {
    EngineChannel channel;
    uint8_t *buffer;
    unsigned raster,lines,ready;
    uint32_t ticket;
    volatile unsigned result;
} shot;
static int rx_locked(void);
static void rx_status(const char *);
static int capture_same(void){
    return rx.phase==RX_VIDEO&&!rx.event&&rx_locked()&&
        !(read32(hdmi[2].regs+0x70)&(1u<<22))&&
        rx_read(0x4434)==shot.raster&&(rx_read(0x4458)&255)==32;
}
static void capture_stop(void){
    rx_write(0x440c,0);
    rx_set(0x4414,2,0);
    rx_read(0x4414);
    rx_write(0x4410,~0u);
}
static int capture_irq(void){
    if(!channel_live(&shot.channel))return 0;
    unsigned st=rx_read(0x4430)&(CAP_ERROR|CAP_LINE|CAP_IDLE);
    if(!st)return 1;
    rx_write(0x4410,st);
    // Ignore initial frames until the receiver has filled its pipeline.
    // A coalesced line and idle event cannot establish their order.
    int fail=(st&CAP_ERROR)||channel_expired(&shot.channel,arm_ticks())||!capture_same();
    if(!fail&&st==CAP_LINE){shot.lines++;return 1;}
    if(!fail&&(st!=CAP_IDLE||shot.lines<7))return 1;
    capture_stop();
    dma_acquire();
    shot.result=fail?2:1;
    return 1;
}
static void capture_finish(int cancel){
    if(!channel_live(&shot.channel))return;
    if(!shot.result&&!cancel&&!channel_expired(&shot.channel,arm_ticks()))return;
    if(!shot.result)capture_stop();
    int clean=gic_route(CAP_IRQ,0)&&shot.result==1&&!(rx_read(0x4414)&2);
    shot.ready=clean&&!cancel&&capture_same();
    // Only a confirmed idle interrupt retires the buffer. A failed bus or
    // interrupted transfer stays fenced, even after a new cable is fitted.
    if(clean)channel_retire(&shot.channel,shot.ticket);
    else channel_cancel(&shot.channel,shot.ticket);
    shot.result=0;
    rx.due=0;
    if(!cancel)rx_status(shot.ready?"HDMI IN (frame ready)":"HDMI IN (capture stopped)");
}
const char *board_grab(void *(*allocate)(uint32_t,unsigned)){
    if(channel_busy(&shot.channel))return channel_draining(&shot.channel)?
        "Capture stopped. Reboot before retrying":"Capture in progress";
    if(shot.ready)return "Save the frame or turn HDMI off first";
    if(rx.phase!=RX_VIDEO||!rx_ready())return "No locked HDMI input";
    unsigned w=rx.timing.width,h=rx.timing.height;
    if(!((w==1920&&h==1080)||(w==1280&&h==720)))return "Use 1080p or 720p RGB8";
    shot.raster=(w<<16)|h;
    if(!capture_same()||(rx_read(0x4414)&2)||rx_read(0x440c))return "Receiver unavailable";
    if(!rx.direct)return "Capture requires direct DMA";
    if(!gic_route(CAP_IRQ,1))return "Capture interrupt unavailable";
    if(!shot.buffer)shot.buffer=allocate(hdmi[2].index,CAP_PAGES);
    if(!dma_span32(shot.buffer,CAP_PAGES*4096u)){
        gic_route(CAP_IRQ,0);
        return "Insufficient contiguous DMA memory";
    }
    rx_set(0x4400,0xff00f001,0x12000001);
    rx_set(0x4418,0xffff0fff,(h/2<<16)|2);
    rx_write(0x4404,(uintptr_t)(shot.buffer+64));
    rx_write(0x4408,(uintptr_t)(shot.buffer+64));
    rx_write(0x4410,~0u);
    rx_write(0x76c,1);
    shot.lines=0;
    rx.due=channel_deadline(arm_ticks(),hz);
    shot.ticket=channel_begin(&shot.channel,rx.due);
    rx_write(0x440c,CAP_LINE|CAP_IDLE|CAP_ERROR);
    dma_release();
    rx_set(0x4414,0x202,0x202);
    rx_status("HDMI IN (capturing)");
    return rx.status;
}
// The desktop owns the page allocator and file handle. A completed frame
// stays immutable until the desktop consumes it or explicitly discards it.
uint8_t *board_frame(unsigned *width,unsigned *height,int consume){
    if(!shot.ready&&!(consume&&shot.buffer&&!channel_busy(&shot.channel)))return NULL;
    *width=shot.raster>>16;*height=shot.raster&65535;
    uint8_t *base=shot.buffer;
    if(consume){
        shot.buffer=NULL;shot.ready=0;
        if(rx.phase==RX_VIDEO)rx_status(rx.name);
    }
    return base;
}
