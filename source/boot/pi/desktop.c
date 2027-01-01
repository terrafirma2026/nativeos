// The shell owns the foreground. Board callbacks only enqueue input.
#define DISPLAY_SIMD 1
#define NATIVE_USB_MODULES 1
#include <string.h>
#include "ui/adapters/live.h"
#include "network/host.h"
#include "drivers/network/wifi/networks.h"
#include "filesystem/ram.h"
#include "board.h"
static Panel panel;
static _Alignas(64) Canvas canvas;
static void desktop_key(unsigned,unsigned);
static void ui_locks(unsigned bits);
void device_turn(void);
#include "drivers/usb/classes/hid/keys.h"
#define LIFE_NOW() pi_ticks()
#include "core/lifecycle.h"
#include "core/memory/pages.h"
#include "ui/desktop/desktop.h"
#include "ui/adapters/framebuffer.h"
#define USB_WORKSPACE
static int is_workspace(unsigned);
static int claim_workspace(unsigned);
static void lost_workspace(unsigned);
static unsigned refresh;
#include "io.h"
#include "drivers/gpu/bcm2711.h"
#include "core/remote.h"
void lab_fault(void){stop("Network fault");}
void lab_async_drain(void){
    if(remote_job.run)stop("Network owner still active");
    remote_call.ready=0;
}
void pi_ssh_status(unsigned state){panel.ssh=state;desk.dirty=1;}
void lab_display(unsigned event){
    if(event<2)pi_ssh_status(event+1);
    if(!event)pi_log("SSH listening on 2222\n");
}
extern void ws_remote_end(void);
extern int ws_remote_active(void);
static void network_turn(void){
    if(pi_transport(remote_job.run!=NULL,remote_call.ready)&&ws_remote_active())
        task_start_pages(&remote_job,&remote_job,ws_remote_end,32);
}
static unsigned hw_pci_count(void){return pi_count;}
static PciInfo hw_pci(unsigned i){
    if(i>=pi_count)return (PciInfo){0};
    PiDevice *p=pi_device+i;
    PciInfo info={.address=i,.id=p->id,.cls=p->cls,.driver=p->driver,.irq=p->irq,
                  .status=p->driver?DEVICE_DETECTED:DEVICE_UNBOUND};
    if(pi_host.cfg&&i==pi_host.index&&xhost_count){
        info.driver="xHCI";info.ports=xhosts[0].ports;
        info.status=xhosts[0].state==X_RUNNING?DEVICE_RUNNING:DEVICE_STOPPED;
        info.reason=xirq_error(xhosts[0].state);
    }
    return info;
}
static void sample_workers(uint64_t elapsed);
#include "ui/adapters/foreground.h"
static void sample_workers(uint64_t elapsed){
    static uint64_t busy[PI_CPUS];
    for(unsigned i=1;i<topology.count;i++){
        PiStats state;
        if(!pi_worker_stats(topology.location[i].core,&state)){
            panel.job[i]=4;
            trace_load(&panel,i,0);
            continue;
        }
        panel.job[i]=!!state.job;
        uint64_t used=state.busy-busy[i];
        busy[i]=state.busy;
        trace_load(&panel,i,used>=elapsed?100:used*100/elapsed);
    }
}
#include "ui/adapters/usb.h"
#include "ui/adapters/usb_inventory.h"
static unsigned hw_usb_count(void){return xhci_count()+(pi_hid.role!=0);}
static UsbInfo hw_usb(unsigned i){
    if(!pi_hid.role||i)return xhci_device(i-(pi_hid.role!=0));
    return (UsbInfo){.controller=pi_controller,.port=1,.vid=pi_hid.vendor,.pid=pi_hid.product,
        .cls=3,.protocol=pi_hid.role,.ready=1,.speed=pi_hid.speed,
        .interval_us=pi_hid.interval,.boot=pi_hid.role};
}
static int ui_diagnostic(unsigned code,unsigned char *buf,unsigned cap){
    (void)code;
    return copy_text((char *)buf,cap,model_name)-(char *)buf;
}
void pi_network(unsigned phase,uint32_t ip,unsigned mbps){
    if(panel.phase==phase&&panel.ip==ip&&panel.mbps==mbps)return;
    panel.phase=phase;panel.ip=ip;panel.mbps=mbps;desk.dirty=1;
}
static void wifi_load(int start){(void)start;}
static int ui_wifi_busy(void){return 0;}
static void ui_wifi_stop(void){}
static int ui_wifi_join(const char *name,const char *pass){(void)name;(void)pass;return 0;}
static const char *ui_wifi_status(void){return "No supported radio";}
static unsigned long long ui_ms(void){return pi_ms();}
static int module_shutdown(void);
static int power_pending;
static const char *ui_power(int off){
    if(!ws_all_idle()||!usb_idle())return "Storage busy";
    if(!usb_flush_all())return "Storage flush failed";
    if(!module_shutdown())return "Driver service busy.";
    audio_quiesce();
    usb_quiesce();
    return pi_power(off);
}
static void board_metrics(void){
    panel.temperature=pi_temperature();
    unsigned seconds=pi_clock(desk.up);
    foreground_time(seconds/3600,seconds/60%60);
}
static BootKeyboard keyboard;
void pi_hid_changed(void){usb_changed();}
void pi_keys(const unsigned char report[8]){
    keyboard_report(&keyboard,report,ticks(),hz);
}
void pi_pointer(int x,int y,int buttons,int wheel){
    panel.pointer=1;panel.buttons=buttons;
    panel.mx=clamp_value(panel.mx+x,0,screen.width-1);
    panel.my=clamp_value(panel.my+y,0,screen.height-1);
    desktop_mouse(panel.mx,panel.my,buttons,wheel);
}
void pi_key(unsigned key,unsigned mods){desktop_key(key,mods);}
void device_turn(void){pi_events();}
static uint8_t ram[LIVE_SECTORS*512] __attribute__((aligned(4096)));
#include "drivers/storage/sd/sdhci.h"
#include "workspace.h"
extern int ws_ready(void);
enum { MAX_DEVICES=128 };
extern int crypto_hash_sha256(unsigned char *,const unsigned char *,unsigned long long);
void boot_image_sha256(const uint8_t *p,uintptr_t n,uint8_t *out){
    crypto_hash_sha256(out,p,n);
}
static int firmware_sha256(const uint8_t *p,uintptr_t n,const uint8_t *expected){
    uint8_t digest[32];
    boot_image_sha256(p,n,digest);
    return !memcmp(expected,digest,sizeof digest);
}
#include "drivers/modules/runtime.h"
#include "drivers/modules/installed.h"
static const PiBoard *boot_board;
static void sample_due(NativeTimer *timer,uint64_t late){
    uint64_t now=timer->due+late;
    refresh=1;
    timer_set(now,now+hz-late%hz,timer);
}
uint64_t pi_io_deadline(uint64_t now){
    if(foreground_pending()||remote_call.ready)return 0;
    uint64_t delay=foreground_delay(now,remaining(now,INT64_MAX,keyboard.due));
    return delay?now+delay:0;
}
static void start_ui(void){
    open_workspace(boot_board);
    driver_restore();
    canvas_init((uint32_t *)&canvas);
    foreground_open();
    pi_log(panel_valid?"Desktop ready\n":"Display unavailable\n");
}
void pi_desktop(const PiBoard *board){
    screen=board->display;
    pixel_select(1);
    copy_text(model_name,sizeof model_name,"Raspberry Pi 4 Model B");
    copy_text(manufacturer,sizeof manufacturer,"Raspberry Pi");
    copy_text(hardware.processor,sizeof hardware.processor,"Arm Cortex-A72");
    extern char __stack[];
    boot_pages=((uintptr_t)__stack+4095)/4096;
    hardware.installed=board->ram;
    hardware.mapping="Direct";
    for(unsigned i=0;i<PI_CPUS;i++){
        if(!(board->cpu_mask&(1u<<i)))continue;
        if(i)panel.job[topology.count]=4;
        topology_add(&topology,(CpuLocation){.core=i,.apic=i});
    }
    panel.phase=NET_ABSENT;
    sound.status="No USB audio device";
    pi_io_start();
    bcm_start();
    boot_board=board;
    if(!task_start_pages(&desktop_job,&desktop_job,start_ui,32))stop("Desktop stack");
    static NativeTimer sample_timer={.fire=sample_due};
    uint64_t last=ticks(),idle=0;
    timer_set(last,last+hz,&sample_timer);
    for(;;){
        foreground_events();
        foreground_io();
        device_turn();
        network_turn();
        if(keyboard.due)keyboard_tick(&keyboard,ticks(),hz);
        foreground_desktop(&last,&idle);
        idle+=pi_wait();
    }
}
