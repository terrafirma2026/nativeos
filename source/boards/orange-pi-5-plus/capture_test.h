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
    assert(strstr(board_snapshot(0),"progress")&&!board_frame(&w,&h,0));
    for(unsigned i=0;i<6;i++){
        capture_pulse(CAP_LINE);capture_pulse(CAP_IDLE);
        assert(!shot.result&&!board_frame(&w,&h,0));
    }
    capture_pulse(CAP_LINE);
    scanout[64]=7;scanout[65]=22;scanout[66]=9;
    scanout[64+1920*1080*3-1]=123;
    capture_pulse(CAP_IDLE);
    assert(shot.result&&!(input[0x4414/4]&2)&&!input[0x440c/4]);
    rx_dispatch();
    assert(!rx.due&&!channel_busy(&shot.channel)&&board_frame(&w,&h,0)==scanout);
    assert(w==1920&&h==1080&&strstr(board_snapshot(1),"Cannot create")&&shot.ready);
    writable=1;
    assert(strstr(board_snapshot(1),"Saved")&&available==free_pages&&!shot.ready);
    assert(!hdmi_irq(211));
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
    assert(board_frame(&w,&h,0)==scanout&&w==1280&&h==720);
    assert(strstr(board_snapshot(-1),"discarded")&&available==free_pages);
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
        assert(channel_draining(&shot.channel)&&!board_frame(&w,&h,0));
        assert(!(input[0x4414/4]&2)&&!input[0x440c/4]&&strstr(board_snapshot(0),"Reboot"));
        // Recreate the simulated machine between destructive fault cases.
        assert(pages_put((uintptr_t)shot.buffer));memset(&shot,0,sizeof shot);
    }
    assert(available==free_pages);
    puts("PASS BGR snapshot, warmup, IRQ retirement, BMP export, cable, DMA and timeout faults");
}
