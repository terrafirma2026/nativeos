// The mock receiver only writes to the admitted pool. Exercise the same
// channel and BMP adapter as the desktop with an exclusive-create file sink.
enum { FILE_NO_HANDLE=-2 };
static int writable;
static int ws_idle(void){return 1;}
static int file_transfer(const char *path,unsigned flags,void *data,unsigned n){
    assert(!strcmp(path,"/workspace/HDMI.bmp")&&flags==(2|8|32));
    if(!writable)return FILE_NO_HANDLE;
    unsigned char *p=data;
    assert(p==scanout&&n==64+1920*1080*3);
    assert(p[0]=='B'&&p[1]=='M'&&p[10]==64&&p[14]==40&&p[26]==1&&p[28]==24);
    assert(p[18]==128&&p[19]==7&&p[22]==200&&p[23]==251&&p[24]==255&&p[25]==255);
    assert(p[64]==7&&p[65]==22&&p[66]==9&&p[n-1]==123);
    return n;
}
#include "ui/adapters/snapshot.h"
static void capture_pulse(unsigned status){
    input[0x4430/4]=status;
    assert(hdmi_irq(211)&&!input[0x4430/4]);
}
static void frame_tick(void){
    now+=hz/60;
    capture_pulse(CAP_LINE);
    capture_pulse(CAP_IDLE);
}
static void take_frame(void *ctx,const uint8_t *pixels,unsigned w,unsigned h,unsigned seq){
    unsigned *seen=ctx;
    assert(shot.posted&&w==1920&&h==1080&&pixels==shot.spare+64);
    assert(pixels!=shot.buffer+64&&seq>*seen&&pixels[0]==(uint8_t)seq);
    *seen=seq;
    if(seq%17==0){
        // IRQ while the consumer still reads this buffer must not recycle it.
        frame_tick();
        assert(pixels==shot.spare+64&&input[0x4404/4]==(uintptr_t)shot.buffer+64);
    }
}
static void check_stream(void){
    unsigned seen=0,w,h;
    VideoSink sink={take_frame,&seen};
    uint64_t before=available,held=pages_get(IO_PAGES-CAP_PAGES,1);
    assert(held&&strstr(board_capture(&sink),"Insufficient")&&pages_put(held));
    assert(available==before&&!shot.buffer&&!shot.spare);
    uint64_t primary=pages_get(1920*1080/1024,1);
    assert(primary&&strstr(board_capture(&sink),"streaming"));
    assert(shot.buffer!=shot.spare&&available+2*CAP_PAGES+2025==before);
    for(unsigned i=0;i<6;i++){frame_tick();assert(!shot.posted);}
    for(unsigned i=0;i<4096;i++){
        uint8_t *old=shot.buffer;
        unsigned seq=shot.sequence+1;
        old[64]=seq;
        now+=hz/60;
        capture_pulse(CAP_LINE);
        assert(input[0x4404/4]==(uintptr_t)shot.spare+64&&input[0x4408/4]==input[0x4404/4]);
        assert(!shot.posted&&seen<seq);
        capture_pulse(CAP_IDLE);
        assert(shot.posted&&shot.spare==old&&hdmi_pending());
        if(i%31==0)frame_tick(); // delay foreground delivery by one input interval
        rx_dispatch();
        assert(!shot.posted&&seen==seq&&!shot.result&&rx.due>now);
    }
    assert(strstr(board_snapshot(0),"Holding"));
    shot.buffer[64]=shot.sequence+1;
    frame_tick();rx_dispatch();
    uint8_t *p=board_frame(&w,&h);
    assert(p==shot.spare&&w==1920&&h==1080&&strstr(board_hdmi(0),"frame ready"));
    for(unsigned i=0;i<90;i++){
        frame_tick();rx_dispatch();
        assert(board_frame(&w,&h)==p&&input[0x4404/4]!=(uintptr_t)p+64);
    }
    assert(strstr(board_snapshot(-1),"discarded")&&shot.stream);
    shot.buffer[64]=shot.sequence+1;frame_tick();rx_dispatch();
    assert(shot.buffer==p&&seen>4096);
    assert(strstr(board_capture_stop(0),"idle")&&channel_live(&shot.channel));
    frame_tick();rx_dispatch();
    assert(!shot.stream&&!shot.ready&&!shot.buffer&&!shot.spare&&!rx.due);
    assert(!channel_busy(&shot.channel)&&pages_put(primary)&&available==before);
    // A pinned frame survives a graceful stop and owns exactly one buffer.
    assert(strstr(board_capture(&(VideoSink){0}),"streaming"));
    for(unsigned i=0;i<10;i++)frame_tick();
    assert(!shot.posted&&shot.sequence==4);
    board_snapshot(0);frame_tick();rx_dispatch();
    p=board_frame(&w,&h);assert(p);
    board_capture_stop(0);frame_tick();rx_dispatch();
    assert(board_frame(&w,&h)==p&&!shot.stream&&available+CAP_PAGES==before);
    board_release_frame();assert(available==before);
    // Saving while a stream remains active releases the pin, never DMA pages.
    assert(strstr(board_capture(&(VideoSink){0}),"streaming"));
    assert(strstr(board_snapshot(0),"Holding"));
    for(unsigned i=0;i<7;i++)frame_tick();
    rx_dispatch();p=board_frame(&w,&h);
    assert(p==scanout);
    p[64]=7;p[65]=22;p[66]=9;p[64+w*h*3-1]=123;
    assert(strstr(board_snapshot(1),"Saved")&&!shot.ready&&available+2*CAP_PAGES==before);
    capture_pulse(CAP_LINE);
    assert(shot.next&&strstr(board_capture_stop(0),"idle"));
    capture_pulse(CAP_IDLE);rx_dispatch();
    assert(!shot.buffer&&!shot.spare&&available==before);
    assert(strstr(board_capture(&(VideoSink){0}),"streaming"));
    assert(strstr(board_hdmi(-1),"idle")&&rx.attached);
    frame_tick();rx_dispatch();
    assert(!rx.attached&&rx.phase==RX_OFF&&!shot.stream&&!shot.ready&&available==before);
    assert(strstr(board_hdmi(1),"starting"));rx_expire();
    rx_fire(0x5010,RX_TIMER);rx_expire();rx_expire();rx_expire();
    for(unsigned i=0;i<15;i++)rx_fire(0x5030,RX_WRITE);
    rx_expire();rx_expire();rx_expire();
    assert(rx.phase==RX_VIDEO&&rx.attached);
    puts("PASS HDMI stream, 4096 frame handoffs, nested IRQs, slow consumer, pin, save and idle stop");
}
static void check_capture(void){
    unsigned w,h;
    uint64_t free_pages=available;
    assert(strstr(board_snapshot(1),"No completed"));
    rx.direct=0;
    assert(strstr(board_snapshot(0),"direct DMA")&&available==free_pages);
    rx.direct=1;route_fail=1;
    assert(strstr(board_snapshot(0),"interrupt")&&available==free_pages);
    route_fail=0;
    uint64_t held=pages_get(sizeof scanout/4096,1);
    assert(held&&strstr(board_snapshot(0),"Insufficient")&&pages_put(held));
    input[0x4458/4]=40;
    assert(strstr(board_snapshot(0),"unavailable")&&available==free_pages);
    input[0x4458/4]=32;
    assert(strstr(board_snapshot(0),"capturing")&&available+CAP_PAGES==free_pages);
    assert(input[0x4404/4]==(uintptr_t)(scanout+64)&&(input[0x4414/4]&2));
    assert(strstr(board_snapshot(0),"progress")&&!board_frame(&w,&h));
    for(unsigned i=0;i<6;i++){
        capture_pulse(CAP_LINE);capture_pulse(CAP_IDLE);
        assert(!shot.result&&!board_frame(&w,&h));
    }
    capture_pulse(CAP_LINE);
    scanout[64]=7;scanout[65]=22;scanout[66]=9;
    scanout[64+1920*1080*3-1]=123;
    capture_pulse(CAP_IDLE);
    assert(shot.result&&!(input[0x4414/4]&2)&&!input[0x440c/4]);
    rx_dispatch();
    assert(!rx.due&&!channel_busy(&shot.channel)&&board_frame(&w,&h)==scanout);
    assert(w==1920&&h==1080&&strstr(board_snapshot(1),"Cannot create")&&shot.ready);
    writable=1;
    assert(strstr(board_snapshot(1),"Saved")&&available==free_pages&&!shot.ready);
    assert(!hdmi_irq(211));
    check_stream();
    input[0x4434/4]=1280u<<16|720;
    input[0x4438/4]=1650u<<16|750;
    input[0x443c/4]=40u<<16|5;
    input[0x4440/4]=220u<<16|20;
    input[0x84/4]=18563;
    rx_fire(0x5030,RX_VALID);rx_expire();
    assert(!strcmp(board_hdmi(0),"HDMI IN 1280x720 60 Hz"));
    assert(strstr(board_snapshot(0),"capturing"));
    capture_pulse(CAP_LINE|CAP_IDLE);
    assert(!shot.lines&&!shot.result);
    for(unsigned i=0;i<7;i++){capture_pulse(CAP_LINE);capture_pulse(CAP_IDLE);}
    rx_dispatch();
    assert(board_frame(&w,&h)==scanout&&w==1280&&h==720);
    assert(strstr(board_snapshot(-1),"discarded")&&available==free_pages);
    for(unsigned fault=0;fault<4;fault++){
        assert(strstr(board_capture(&(VideoSink){0}),"streaming"));
        for(unsigned i=0;i<6;i++)frame_tick();
        capture_pulse(CAP_LINE);
        assert(shot.next);
        if(!fault)capture_pulse(CAP_IDLE|CAP_LINE);
        if(fault==1)rx_expire();
        if(fault==2)capture_pulse(CAP_ERROR);
        if(fault==3)capture_finish(1);
        rx_dispatch();
        assert(channel_draining(&shot.channel)&&!board_frame(&w,&h));
        assert(available+2*CAP_PAGES==free_pages&&!shot.posted&&!shot.stream);
        assert(pages_put((uintptr_t)shot.buffer)&&pages_put((uintptr_t)shot.spare));
        memset(&shot,0,sizeof shot);
    }
    for(unsigned fault=0;fault<5;fault++){
        assert(strstr(board_snapshot(0),"capturing"));
        if(!fault)rx_expire();
        if(fault==1)capture_pulse(1);
        if(fault==2){
            input[0x4434/4]=1920u<<16|1080;
            capture_pulse(CAP_LINE);
            input[0x4434/4]=shot.raster;
        }
        if(fault==3){
            gpio[0x70/4]=1<<22;
            capture_pulse(CAP_LINE);
            gpio[0x70/4]=0;
        }
        if(fault==4)capture_finish(1);
        rx_dispatch();
        assert(channel_draining(&shot.channel)&&!board_frame(&w,&h));
        assert(!(input[0x4414/4]&2)&&!input[0x440c/4]&&strstr(board_snapshot(0),"Reboot"));
        // Recreate the simulated machine between destructive fault cases.
        assert(pages_put((uintptr_t)shot.buffer));memset(&shot,0,sizeof shot);
    }
    assert(available==free_pages);
    puts("PASS BGR snapshot, warmup, IRQ retirement, BMP export, cable, DMA and timeout faults");
}
