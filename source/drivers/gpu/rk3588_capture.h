// A progressive BGR24 receiver. Each destination covers the full raster
// envelope since an input can change mode before the next interrupt.
#include "core/dma.h"
enum { CAP_IRQ=211, CAP_LINE=256, CAP_IDLE=128, CAP_ERROR=0x67,
       CAP_BYTES=4096*2160*3, CAP_PAGES=(CAP_BYTES+64+4095)/4096 };
static struct {
    EngineChannel channel;
    uint8_t *buffer,*spare;
    VideoSink sink;
    unsigned raster,lines,stream,next,completed;
    volatile unsigned ready,pin;
    uint32_t ticket;
    volatile unsigned result,posted,stop,sequence;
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
static void capture_target(uint8_t *base){
    rx_write(0x4404,(uintptr_t)(base+64));
    rx_write(0x4408,(uintptr_t)(base+64));
}
static int capture_irq(void){
    if(!channel_live(&shot.channel))return 0;
    unsigned st=rx_read(0x4430)&(CAP_ERROR|CAP_LINE|CAP_IDLE);
    if(!st)return 1;
    rx_write(0x4410,st);
    if(shot.result)return 1;
    uint64_t now=arm_ticks();
    int fail=(st&CAP_ERROR)||channel_expired(&shot.channel,now)||!capture_same();
    if(!fail&&st==CAP_LINE){
        if(shot.lines<7)shot.lines++;
        // Arm a new target at mid-frame. Keep writing the current one if
        // the foreground still owns the previous frame.
        if(shot.stream&&shot.lines==7&&!shot.stop&&!shot.next&&!shot.posted&&!shot.ready){
            capture_target(shot.spare);
            shot.next=1;
        }
        return 1;
    }
    // Mixed line/idle flags have no observable order. Never publish a
    // destination on ambiguous ownership.
    if(!fail&&st!=CAP_IDLE){
        if(!shot.next)return 1;
        fail=1;
    }
    if(!fail&&!shot.stop){
        if(shot.lines<7)return 1;
        if(shot.stream){
            channel_arm(&shot.channel,channel_deadline(now,hz));
            rx.due=shot.channel.end;
            shot.sequence++;
            if(shot.next){
                uint8_t *done=shot.buffer;
                shot.buffer=shot.spare;shot.spare=done;
                shot.next=0;
                if(shot.sink.frame||shot.pin){
                    shot.completed=shot.sequence;
                    shot.posted=1;
                }
            }
            return 1;
        }
    }
    capture_stop();
    dma_acquire();
    shot.result=fail?2:1;
    return 1;
}
static void capture_drop(uint8_t **p){
    if(*p)arm_dma_free(*p);
    *p=NULL;
}
static void capture_finish(int cancel){
    if(!channel_live(&shot.channel))return;
    if(!cancel&&!shot.result&&!channel_expired(&shot.channel,arm_ticks())){
        if(shot.posted){
            dma_acquire();
            // Keep posted set throughout the callback, including nested IRQs.
            if(shot.pin){shot.ready=1;shot.pin=0;rx_status("HDMI IN (streaming, frame ready)");}
            if(shot.sink.frame)shot.sink.frame(shot.sink.context,shot.spare+64,
                shot.raster>>16,shot.raster&65535,shot.completed);
            shot.posted=0;
        }
        return;
    }
    if(!shot.result)capture_stop();
    int clean=gic_route(CAP_IRQ,0)&&shot.result==1&&!(rx_read(0x4414)&2);
    unsigned stop=shot.stop;
    // Only confirmed idle retires DMA storage. An unconfirmed transfer
    // stays fenced, even after a new cable is fitted.
    if(clean){
        channel_retire(&shot.channel,shot.ticket);
        if(shot.stream){
            capture_drop(&shot.buffer);
            if(shot.ready&&stop!=2){shot.buffer=shot.spare;shot.spare=NULL;}
            else {capture_drop(&shot.spare);shot.ready=0;}
        }else{
            shot.ready=!cancel&&!stop&&capture_same();
            if(!shot.ready)capture_drop(&shot.buffer);
        }
    }else{
        channel_cancel(&shot.channel,shot.ticket);
        shot.ready=0;
    }
    shot.stream=shot.stop=shot.posted=shot.result=shot.next=shot.pin=0;
    shot.sink=(VideoSink){0};
    rx.due=0;
    if(stop==2&&!cancel)board_hdmi(-1);
    else if(!cancel)rx_status(shot.ready?"HDMI IN (frame ready)":"HDMI IN (capture stopped)");
}
const char *board_capture(const VideoSink *sink){
    if(channel_draining(&shot.channel))return "Capture stopped. Reboot before retrying";
    if(shot.ready)return "Save the frame or turn HDMI off first";
    if(channel_live(&shot.channel)){
        if(sink||!shot.stream||shot.stop)return "Capture in progress";
        shot.pin=1;
        return "Holding the next frame";
    }
    if(rx.phase!=RX_VIDEO||!rx_ready())return "No locked HDMI input";
    unsigned w=rx.timing.width,h=rx.timing.height;
    if(!((w==1920&&h==1080)||(w==1280&&h==720)))return "Use 1080p or 720p RGB8";
    shot.raster=(w<<16)|h;
    if(!capture_same()||(rx_read(0x4414)&2)||rx_read(0x440c))return "Receiver unavailable";
    if(!rx.direct)return "Capture requires direct DMA";
    if(!gic_route(CAP_IRQ,1))return "Capture interrupt unavailable";
    shot.buffer=arm_dma_pages(hdmi[2].index,CAP_PAGES);
    if(sink&&shot.buffer)shot.spare=arm_dma_pages(hdmi[2].index,CAP_PAGES);
    if(!shot.buffer||(sink&&!shot.spare)){
        capture_drop(&shot.buffer);
        gic_route(CAP_IRQ,0);
        return "Insufficient contiguous DMA memory";
    }
    shot.stream=sink!=NULL;shot.sequence=0;
    if(sink)shot.sink=*sink;
    rx_set(0x4400,0xff00f001,0x12000001);
    rx_set(0x4418,0xffff0fff,(h/2<<16)|2);
    capture_target(shot.buffer);
    rx_write(0x4410,~0u);
    rx_write(0x76c,1);
    shot.lines=0;
    rx.due=channel_deadline(arm_ticks(),hz);
    shot.ticket=channel_begin(&shot.channel,rx.due);
    rx_write(0x440c,CAP_LINE|CAP_IDLE|CAP_ERROR);
    dma_release();
    rx_set(0x4414,0x202,0x202);
    rx_status(shot.stream?"HDMI IN (streaming)":"HDMI IN (capturing)");
    return rx.status;
}
uint8_t *board_frame(unsigned *width,unsigned *height){
    if(!shot.ready)return NULL;
    *width=shot.raster>>16;*height=shot.raster&65535;
    return shot.stream?shot.spare:shot.buffer;
}
void board_release_frame(void){
    if(!shot.ready)return;
    if(!shot.stream)capture_drop(&shot.buffer);
    else dma_release();
    shot.ready=0;
    if(rx.phase==RX_VIDEO)rx_status(shot.stream?"HDMI IN (streaming)":rx.name);
}
const char *board_capture_stop(int disconnect){
    if(channel_live(&shot.channel)){
        if(disconnect||!shot.stop)shot.stop=disconnect?2:1;
        return "Stopping HDMI capture at idle";
    }
    return "Capture inactive";
}
