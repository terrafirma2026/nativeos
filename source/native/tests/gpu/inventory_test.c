// Feed synthetic PCI, display registers, reported GOP surfaces and timer
// events through the real controller. No physical addresses are accessed.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/gpu/output.h"
#include "../../../display/raster.h"
#include "ui/adapters/displays.h"

enum {W=640,H=480,SECOND=2<<20,BACK=0x140000,MT_UC=0,MT_WC=1,APP_SETTINGS=1};
#include "skl_fixture.h"
static _Alignas(4096) uint32_t ram[(20<<20)/4];
#define REG(off) hw[(off)/4]
#define HPD REG(0xc4000)
enum {PORT_B=1<<21,PORT_C=1<<22};
typedef struct {Display mode;uint64_t bytes;char name[32];unsigned hz;} GpuSurface;
static GpuSurface gpu_fb[8];
static unsigned gpu_count;
#include "drivers/gpu/layout.h"
#include "platform/types.h"
#include "platform/pci_device.h"
enum { MAX_DEVICES=1 };
static Device devices[]={{.assigned=1,.id=0x19128086,.class_rev=0x03000001,
    .key=0x80001000,.bar={0,0,8},.length={sizeof hw,0,sizeof ram}}};
static unsigned device_count=1;
#include "platform/pci_index.h"
static unsigned pci_read(unsigned key,unsigned reg){
    assert(key==devices->key&&reg==4);return 2;
}
static uint64_t pci_base(const Device *d,unsigned i){
    assert(d==devices&&(i==0||i==2));return (uintptr_t)(i?ram:hw);
}
static int display_mapping(uint64_t a,uint64_t n,int registers){
    if(registers)return a==(uintptr_t)hw&&n==sizeof hw;
    return a>=(uintptr_t)ram&&a+n<=(uintptr_t)ram+sizeof ram;
}
static uint64_t frame_bytes(void){return (uint64_t)screen.pitch*screen.height*4;}
static Canvas canvas;
static SceneList scratch;
static uint64_t pages_get(unsigned count,int dma){
    assert(count==(sizeof scratch+4095)/4096&&!dma);return (uintptr_t)&scratch;
}

typedef struct NativeTimer NativeTimer;
struct NativeTimer {void (*fire)(NativeTimer *,uint64_t);uint64_t due;};
static uint64_t ticks(void){return now;}
static uint64_t ticks_ms(unsigned ms){return ms;}
static uint64_t hz=1000;
static int timer_at_ticks(uint64_t t,NativeTimer *p){p->due=t;return 1;}
static void timer_after_us(unsigned us,NativeTimer *p){p->due=now+(us+999)/1000;}
static int tick_before(uint64_t a,uint64_t b){return (int64_t)(a-b)<0;}
static void timer_after_ms(unsigned ms,NativeTimer *t){t->due=now+ms;}
static void timer_cancel(NativeTimer *t){t->due=0;}
static void fire(NativeTimer *t){
    assert(t->due&&t->fire);
    if(now<t->due)now=t->due;
    uint64_t late=now-t->due;
    t->due=0;t->fire(t,late);
}
static struct {int showing,dirty,borrowed,frame;} desk;
static struct {int mx,my,pointer;} panel;
static int clock_ready,panel_valid;
static unsigned reflows,syncs;
static void display_reflow(void){reflows++;}
static Damage desktop_primary(void){
    Damage p={0,0,screen.width,screen.height};
    ui_primary_rect(&p);return p;
}
static int shown(int app){return app==APP_SETTINGS;}
static void device_sync(void){syncs++;}
static int recall_display(MonitorList *list){(void)list;return 0;}
static void restore_display(void){}
static unsigned kept_id,kept_rate;
static void save_mode(unsigned id,unsigned rate){kept_id=id;kept_rate=rate;}
static void copy_text(char *out,unsigned n,const char *s){snprintf(out,n,"%s",s);}
#include "drivers/gpu/timing.h"
static GpuTimings gpu_timings[DISPLAY_MAX];
static struct {unsigned scale;} displays={100};
static uint64_t gpu_irqs;
enum {VECTOR_GPU=0xea};
static int no_route;
static int device_irq_start(Device *d,unsigned vector,unsigned slots,unsigned *mode){
    assert(d==devices&&vector==VECTOR_GPU&&!slots&&!*mode);
    return *mode=!no_route;
}
static int irq_stop(Device *d,unsigned *mode,void *pin){
    assert(d==devices&&*mode&&!pin);
    *mode=0;
    return 1;
}
#include "drivers/gpu/driver.h"

static void route(unsigned pipe,unsigned port,unsigned offset){
    unsigned d=pipe*0x1000;
    REG(0x70008+d)=0xc0000000;
    REG(0x70180+d)=0x84000000;
    REG(0x70188+d)=W/16;
    REG(0x70190+d)=((H-1)<<16)|(W-1);
    REG(0x6001c+d)=((W-1)<<16)|(H-1);
    REG(0x7019c+d)=REG(0x701ac+d)=offset;
    REG(0x60000+d)=(799u<<16)|(W-1);
    REG(0x6000c+d)=REG(0x60010+d)=(524u<<16)|(H-1);
    REG(0x60400+d)=0x80000000u|(port<<28);
    REG(0x64000+port*0x100)=0x80000000;
}
static void start(int dual){
    memset(&gpu,0,sizeof gpu);memset(&connected,0,sizeof connected);
    memset(hw,0,sizeof hw);memset(ram,0,sizeof ram);
    monitor_revision=0;desk.showing=0;clock_ready=0;
    assert(canvas_bytes()==sizeof canvas);
    canvas_init((uint32_t *)&canvas);
    REG(0x45404)=0x50000000;
    route(0,1,0);HPD=PORT_B;
    screen=(Display){ram,W,H,W,0};
    gpu_fb[0]=(GpuSurface){screen,dual?SECOND:sizeof ram,"Left",60};
    gpu_count=1;
    if(dual){
        route(1,2,SECOND);HPD|=PORT_C;
        gpu_fb[1]=(GpuSurface){{ram+SECOND/4,W,H,W,0},SECOND,"Right",75};
        gpu_count++;
    }
    gpu_start();desk.showing=1;
    assert(gpu.kind==GPU_INTEL&&gpu_name(devices)&&gpu.pipe==0);
}
static void cables(void){
    start(1);
    UiMonitor list[DISPLAY_MAX];
    assert(ui_monitors(list)==2&&outputs.count==2&&!surface->scratch);
    assert(list[0].primary&&list[0].hz==60&&list[1].hz==75&&list[1].id==18);
    list[0].primary=0;list[0].x=-W;list[1].primary=1;list[1].x=0;
    assert(ui_arrange(list,2)&&outputs.primary==1&&panel.mx==W+W/2);
    panel.pointer=1;
    panel.mx=W+10;panel.my=30;
    list[0].x=0;list[0].y=H;
    assert(ui_arrange(list,2)&&panel.mx==10&&panel.my==30);
    list[0].x=-W;list[0].y=0;
    assert(ui_arrange(list,2)&&panel.mx==W+10&&panel.my==30);
    panel.pointer=0;
    unsigned rev=ui_display_revision();
    HPD=UINT32_MAX;ui_detect();
    assert(ui_display_revision()==rev&&!ui_arrange(list,2)&&outputs.primary==1);
    // A short cable bounce must not move the desktop.
    HPD=PORT_B;gpu_detect_later();
    assert(graphics_begin()&&gpu.debouncing);
    HPD=PORT_B|PORT_C;fire(&gpu.confirm);
    assert(graphics_begin()&&!gpu.debouncing&&ui_display_revision()==rev&&outputs.primary==1);
    HPD=PORT_C;desk.frame=1;ui_detect();desk.frame=0;
    assert(gpu.rescan&&graphics_begin()&&gpu.debouncing&&ui_display_revision()==rev);
    fire(&gpu.confirm);
    assert(graphics_begin()&&outputs.count==1&&screen.pixels==ram+SECOND/4);
    assert(ui_monitors(list)==1&&list[0].id==18&&list[0].primary&&!list[0].hz);
    HPD=PORT_B|PORT_C;gpu_detect_later();
    assert(graphics_begin()&&gpu.debouncing&&outputs.count==1);
    fire(&gpu.confirm);
    assert(graphics_begin()&&ui_monitors(list)==2&&list[1].primary&&outputs.count==2);
    assert(screen.width==2*W&&outputs.heads[0].x==W&&outputs.heads[1].x==0);
    // HPD without an active buffer or a trained route is inventory only.
    REG(0x64100)=0;ui_detect();
    assert(outputs.count==1&&ui_monitors(list)==2&&!list[0].active&&!list[0].selectable);
    REG(0x64100)=0x80000000;ui_detect();
    assert(outputs.count==2&&outputs.primary==1);
    HPD=0;ui_detect();assert(!outputs.count&&!ui_monitors(list));
    route(1,2,0);HPD=PORT_B|PORT_C;ui_detect();
    assert(outputs.count==1&&ui_monitors(list)==2&&list[1].mirrored&&!list[1].selectable);
    assert(reflows==syncs&&syncs>=5);
    graphics_shutdown();
    puts("PASS Intel connector debounce, invalid reads, independent routes, primary retention and clones");
}
static void frame(unsigned color){
    assert(graphics_begin());begin_frame();emit_op(0,0,W,H,FILL,0,color);
    panel_valid=present_frame(0,raster_span);assert(panel_valid);gpu_present();
}
static void timeout_test(void){
    start(0);
    assert(gpu.distance==BACK&&surface->scratch);
    frame(1);assert(!gpu.pending&&ram[0]==1&&!surface->initialized);
    clock_ready=1;frame(2);
    assert(gpu.pending&&REG(0x7019c)==BACK&&!graphics_begin());
    uint32_t first=gpu.pending;
    assert(channel_active(&gpu.flip,first));
    gpu_present();assert(gpu.pending==first&&channel_pending(&gpu.flip)==1);
    assert(gpu.irq&&gpu.latch.due==gpu.flip.end&&REG(SKL_MASTER)==1u<<31);
    assert(REG(0x4440c)==8&&!(REG(0x44404)&8));
    gpu_irqs++;gpu_flip_irq(); // unrelated source
    REG(0x44408)=8;gpu_irqs++;gpu_flip_irq(); // stale flip
    assert(gpu.pending==first&&gpu.latch.due==gpu.flip.end);
    REG(0x701ac)=BACK;gpu_flip_irq();assert(gpu.pending==first);
    gpu_irqs++;gpu_flip_irq();REG(0x44408)=0;
    assert(!gpu.latch.due);
    assert(!gpu.pending&&!channel_busy(&gpu.flip)&&gpu.front==1&&gpu.retired==1);
    frame(3);assert(gpu.pending&&!REG(0x7019c)&&REG(0x701ac)==BACK);
    assert(gpu.pending!=first&&!channel_active(&gpu.flip,first));
    now=gpu.flip.end;fire(&gpu.latch);
    assert(channel_draining(&gpu.flip));
    assert(!gpu.pending&&gpu.failures==1&&!surface->scratch&&!panel_valid&&desk.dirty);
    assert(screen.pixels==ram+BACK/4);
    frame(4);
    assert(ram[0]==3&&ram[BACK/4]==4&&ram[BACK/4+W*H-1]==4&&!gpu.pending);
    // Reconnect with the last confirmed surface still on screen.
    REG(0x7019c)=BACK;
    HPD=0;ui_detect();HPD=PORT_B;ui_detect();
    assert(outputs.count==1&&screen.pixels==ram+BACK/4);
    frame(5);assert(ram[0]==3&&ram[BACK/4]==5);
    REG(0x7019c)=REG(0x701ac)=0;
    frame(6);assert(ram[0]==6&&ram[BACK/4]==5&&!gpu.front);
    assert(!channel_busy(&gpu.flip)&&gpu.retired==1);
    graphics_shutdown();
    assert(!REG(0x7019c)&&screen.pixels==ram&&!gpu.latch.due&&!gpu.confirm.due);
    puts("PASS Intel live-address latch, timeout redraw on page one, reconnect and boot page restore");
}
static void route_test(void){
    start(0);clock_ready=1;no_route=1;frame(1);no_route=0;
    assert(!gpu.pending&&!gpu.irq&&!surface->scratch&&!REG(SKL_MASTER));
    graphics_shutdown();
    start(0);clock_ready=1;REG(SKL_MASTER)=1u<<31;frame(1);
    assert(!gpu.irq&&!gpu.pending&&REG(SKL_MASTER)==1u<<31);
    graphics_shutdown();
    start(0);clock_ready=1;REG(0x44404)=~0u;frame(1);
    REG(0x701ac)=BACK;
    fire(&gpu.latch);
    assert(!gpu.pending&&gpu.retired==1&&!gpu.latch.due);
    graphics_shutdown();
    assert(!gpu.irq&&!REG(SKL_MASTER)&&!REG(0x4440c)&&REG(0x44404)==~0u);
    puts("PASS flip IRQ ownership, unavailable route, boundary completion and mask restore");
}
static void shutdown_test(void){
    start(0);clock_ready=1;frame(1);
    assert(gpu.pending&&gpu.latch.due);
    graphics_shutdown();
    assert(channel_draining(&gpu.flip)&&!gpu.pending&&!gpu.latch.due);
    REG(0x701ac)=BACK;
    gpu.latch.fire(&gpu.latch,0);
    assert(!gpu.retired&&!gpu.front&&!gpu.latch.due&&!gpu.failures);
    puts("PASS shutdown fences late Intel latch callbacks");
}
static void superseded_test(void){
    start(0);clock_ready=1;frame(1);
    REG(0x701ac)=BACK;REG(0x7019c)=0;
    fire(&gpu.latch);
    assert(!gpu.retired&&gpu.failures==1&&channel_draining(&gpu.flip));
    assert(!surface->scratch&&!gpu.pending&&!gpu.latch.due);
    graphics_shutdown();
    puts("PASS a superseded surface cannot release the old front page");
}
static void settle(void){
    for(unsigned i=0;gpu_switching()&&i<200;i++){
        assert(!graphics_begin()&&!ui_confirm_mode(1));
        hardware(trial.intel.applying_old);
        fire(&trial.timer);
        assert(trial.due);
        gpu_service();
    }
    assert(!gpu_switching());
}
static void switch_test(void){
    memset(&gpu,0,sizeof gpu);memset(&connected,0,sizeof connected);
    monitor_revision=0;desk.showing=0;clock_ready=1;
    canvas_init((uint32_t *)&canvas);
    sink_start();screen.pixels=ram;
    gpu_fb[0]=(GpuSurface){screen,sizeof ram,"DP",60};gpu_count=1;
    gpu_timings[0]=(GpuTimings){.mode={hd,full50,full50},.count=3};
    gpu_start();desk.showing=1;
    assert(gpu.kind==GPU_INTEL&&gpu.pipe==0&&surface->scratch);
    UiMode options[UI_MODE_MAX];unsigned current,rev=monitor_revision;
    assert(!ui_modes(18,options,&current));
    assert(ui_modes(17,options,&current)==3&&!current&&options[0].millihz==60000);
    assert(options[1].width==1280&&options[2].millihz==50000);
    assert(!ui_try_mode(17,0,rev)&&!ui_try_mode(17,1,rev+1)&&!ui_try_mode(17,3,rev));
    HPD=0;assert(!ui_try_mode(17,1,rev));HPD=PORT_B;
    assert(!memcmp(snapshot,hw,sizeof hw));
    assert(ui_try_mode(17,1,rev)&&gpu_switching()&&!surface->scratch);
    settle();
    assert(ui_mode_trial()==15&&screen.width==1280&&screen.height==720&&screen.pitch==1920);
    assert(!surface->scratch&&monitor_revision!=rev);
    fire(&trial.timer);desk.frame=1;gpu_service();
    assert(trial.due&&ui_mode_trial()==1);
    desk.frame=0;gpu_service();settle();
    assert(!ui_mode_trial()&&surface->scratch&&screen.width==1920&&screen.height==1080);
    assert(ui_modes(17,options,&current)==3&&ui_try_mode(17,2,monitor_revision));
    settle();assert(!kept_id&&ui_confirm_mode(1)&&surface->scratch&&!trial.timer.due);
    assert(kept_id==17&&kept_rate==50000);
    assert(ui_modes(17,options,&current)>=2&&options[0].millihz==50000);
    // Replaying an already confirmed mode never opens another visible
    // countdown, changes the last explicit choice or leaves a timer armed.
    assert(mode_request(17,1,monitor_revision,1)&&!ui_mode_trial());
    settle();
    assert(!ui_mode_trial()&&!trial.timer.due&&screen.width==1280&&kept_rate==50000);
    assert(ui_modes(17,options,&current)>=2&&options[0].millihz==60000);
    assert(ui_try_mode(17,1,monitor_revision));settle();
    HPD=0;ui_detect();assert(!ui_mode_trial()&&!connected.count&&!trial.timer.due);
    HPD=PORT_B;ui_detect();
    assert(connected.count==1&&ui_modes(17,options,&current)==1);
    assert(!ui_try_mode(17,1,monitor_revision)&&!gpu.failures);
    graphics_shutdown();
    puts("PASS full DP trial, asynchronous restore across a redraw, live rate, keep and unplug");
}
static void family_test(void){
    assert(skylake_graphics(0x19028086)&&skylake_graphics(0x19328086));
    assert(!skylake_graphics(0x191210de)&&!skylake_graphics(0x59128086));
    devices[0].id=0x19168086;
    start(0);
    assert(gpu.kind==GPU_INTEL&&connected.count==1&&!gpu.distance&&!surface->scratch);
    graphics_shutdown();
    devices[0].id=0x19128086;
    puts("PASS alternate Skylake PCI ID detection and unsupported hardware guards");
}
int main(void){pci_index();cables();timeout_test();route_test();shutdown_test();superseded_test();family_test();switch_test();}
