// i686. The foreground owns the filesystem and UI. No native
// x86-64 modules or host ABI are linked into this image.
#include <string.h>
#define DISPLAY_SIMD 1
#define BOARD_DISPLAY_ADAPTER 0x686
#define NATIVE_USB_MODULES 1
#include "core/cpu/vector.h"
#include "info.h"
#include "core/memory/pages.h"
#include "drivers/gpu/pointer.h"
#include "core/interrupts/vectors.h"
#include "ui/adapters/live.h"
#include "drivers/network/wifi/networks.h"
#include "drivers/usb/classes/hid/keys.h"
#include "filesystem/ram.h"
#include "platform/types.h"
#include "network/wire.h"
#include "drivers/pci/scan.h"

static CpuTopology cpu_topology;
static Panel panel;
static _Alignas(64) Canvas canvas;
static void admit_ram(uint64_t address,uint64_t pages){
    if(!pages_add(address,pages))mb_fail("Bad RAM map");
}
static uint64_t epoch;
#include "core/timers/tsc.h"
#include "core/timers/ordered.h"
#include "core/timers/timer.h"
#include "core/timers/epoch.h"
static void pit_next(NativeTimer *next);
#define LIFE_NOW() ticks()
#include "core/lifecycle.h"
static void ui_locks(unsigned);
void device_turn(void);
#include "ui/desktop/desktop.h"
#include "pc32.h"
#include "io32.h"
#include "platform/power.h"
#include "ui/adapters/foreground.h"
#include "ui/adapters/usb.h"
#include "drivers/storage/nvme/storage.h"
#include "drivers/storage/nvme/nv_irq.h"
#include "storage.h"
extern int ws_ready(void);
#include "drivers/modules/runtime.h"
#include "drivers/modules/installed.h"
static unsigned long long ui_ms(void){return (ticks()-epoch)/(hz/1000);}
void device_turn(void){ps_service();}
static void arm(unsigned count){
    out8(0x43,0x30);
    out8(0x40,count);out8(0x40,count>>8);
}
// The PIT takes a low and a high byte. Keep both writes together even
// if a previous timer expires during a foreground rearm.
static void pit_delay(uint64_t delay){
    unsigned count=delay>=hz/20?59659:(delay*1193182+hz-1)/hz;
    arm(count<2?2:count);
}
static void pit_next(NativeTimer *next){
    uint64_t left=next->due-ticks();
    if((int64_t)left>0)pit_delay(left);
}
static void timer_rearm(void){
    if(!timers.direct||!timers.head||!hz)return;
    unsigned flags;
    __asm__ volatile("pushfl; popl %0; cli":"=r"(flags)::"memory");
    pit_next(timers.head);
    if(flags&512)__asm__ volatile("sti":::"memory");
}
static void start_clock(void){
    unsigned a,b,c,d;
    __cpuid(1,a,b,c,d);
    if(!(d&16))mb_fail("Missing TSC");
    topology_init(&cpu_topology,(CpuLocation){.hardware_id=b>>24});
    if(__get_cpuid_max(0x80000000,NULL)>=0x80000004){
        unsigned id[12];
        for(unsigned i=0;i<3;i++){
            unsigned *v=id+i*4;
            __cpuid(0x80000002+i,v[0],v[1],v[2],v[3]);
        }
        memcpy(hardware.processor,id,48);
    }
    // Use one PIT interrupt to calibrate uptime on CPUs without CPUID.15H.
    arm(11932);epoch=ticks();
    __asm__ volatile("sti":::"memory");
    while(!calibrated)__asm__ volatile("pause":::"memory");
    __asm__ volatile("cli":::"memory");
    hz=(ticks()-epoch)*100;
    if(hz<1000000)mb_fail("PIT calibration failed");
}
#include "drivers/bind.h"
#include "drivers/stop.h"
static IoTask phy_job;
#include "ui/adapters/hardware.h"
#include "ui/adapters/framebuffer.h"
#include "ui/adapters/settings.h"
static void save_sound(void){ /* i686 preferences last for this session. */ }
#include "ui/adapters/wifi.h"
static int ui_diagnostic(unsigned code,unsigned char *out,unsigned cap){
    (void)code;
    char *start=(char *)out;
    return copy_text(start,cap,live_mode?"i686 Live   /   RAM workspace":"i686   /   Installed workspace")-start;
}
static const char *ui_power(int off){
    if(off&&!pm_control[0])return "ACPI shutdown unavailable.";
    if(phy_job.run||!drivers_idle())return "Device busy.";
    if(!settings_drain())return settings_warning;
    if(!ws_all_idle()||!nv_power_idle())return "Storage busy.";
    if(!usb_flush_all())return "USB storage is busy.";
    if(!module_shutdown())return "Driver service busy.";
    power_pending=1;
    if(io_slots[WAKE_WIFI])io_signal(&io_slots[WAKE_WIFI]);
    const char *error=drivers_stop();
    if(!error){
        if(off)acpi_power_off();
        else{
            if(restart_port)acpi_restart();
            ps_write(0x64,0xfe);
        }
        error="Power request failed. Power cycle.";
    }
    // The queues are offline. Never resume the desktop on a failed reset.
    power_dialog.error=error;
    desk.dirty=1;
    desktop_draw();
    mb_fail(error);
}
static void board_metrics(void){
    PcTime t;
    if(rtc_sample(&t))foreground_time(t.hour,t.minute);
    else if(!desk.time[0])copy_text(desk.time,sizeof desk.time,"--:--");
}
// The i686 desktop handles ARP and ICMP without a TCP service.
static void online_service(void){
    UINT8 *packet;
    int n=wired_receive(&packet,0);
    if(n>0)wired_reply(packet,n);
}
static void online_end(void){quiet_until=lease_due=0;}
#include "network/dhcp.h"
static WiredService net;
static void start_link(void){
    wired_start(&net);
    while(net.starting){
        UINT64 due=wired_step(&net),now=ticks();
        if(net.starting&&tick_before(now,due))io_delay(due-now);
    }
}
static __attribute__((cold)) void open_desktop(void){
    storage_start();
    driver_restore();
    bt_storage_online();
    if(!lab_enabled)mb_fail("Workspace unavailable");
    foreground_open();
    if(virt.common)wired_start(&net);
    else if(nic_key&&!task_start(&phy_job,&phy_job,start_link))mb_fail("Ethernet stack");
    mb_log("Desktop ready\n");
}
static __attribute__((cold)) void mb_setup(uint8_t *mb){
    mb_log("NativeOS i686\n");
    mb_parse(mb,32);
    acpi_root(info.root);
    acpi_power_prepare();
    mb_memory(admit_ram);
    boot_pages=((uintptr_t)image_end-0x200000+4095)/4096;
    if(info.wall)boot_pages+=1920*1080*4/4096;
    pc_input();
    Simd simd={0};
    pixel_select(vector_enable(&simd));
    start_clock();
    PcTime date;
    if(rtc_sample(&date))wall_seed_fields(date.year,date.month,date.day,date.hour,date.minute,date.second,ticks());
    panel.phase=NET_ABSENT;
    start_network_clock();
    pci_discover();
    start_io();
    if(info.disk&&!clock_ready)mb_fail("Boot disk needs APIC and direct DMA");
    mb_storage();
    if(clock_ready){drivers_probe();drivers_attach();}
    if(info.catalog_size&&info.catalog_size<=sizeof seed_data){
        memcpy(seed_data,info.catalog,info.catalog_size);
        seed_size=info.catalog_size;
    }
    canvas_init((uint32_t*)&canvas);
    if(info.wall){outputs.wall_w=1920;outputs.wall_h=1080;canvas_background(info.wall);}
    if(!task_start_pages(&desktop_job,&desktop_job,open_desktop,32))mb_fail("Desktop stack");
}
void multiboot_main(uint8_t *mb){
    mb_setup(mb);
    uint64_t last=ticks(),idle=0;
    for(;;){
        __asm__ volatile("sti":::"memory");
        foreground_events();
        if(wifi.scanning||radio_cancel)radio_turn(ticks(),1);
        foreground_io();
        int online=ready_ui&&nic_key&&!phy_job.run;
        uint64_t due=online?wired_step(&net):0;
        device_turn();
        foreground_desktop(&last,&idle);
        __asm__ volatile("cli":::"memory");
        if(ps_head!=ps_tail||foreground_pending())continue;
        uint64_t start=ticks();
        uint64_t delay=foreground_delay(start,INT64_MAX);
        delay=radio_window(start,delay);
        if(due)delay=remaining(start,delay,due);
        if(online)delay=ether_delay(start,delay);
        if(!delay)continue;
        if(delay<INT64_MAX)pit_delay(delay);
        unsigned seq=foreground_irqs;
        __asm__ volatile("sti":::"memory");
        while(foreground_irqs==seq)__asm__ volatile("pause":::"memory");
        __asm__ volatile("cli":::"memory");
        idle_waits++;
        idle+=ticks()-start;
    }
}
